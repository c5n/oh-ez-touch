/**
 * @file ha_http.c
 *
 * See ha_http.h.
 */
#include "ha_http.h"

#include "ha_ws.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "esp_log.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static const char *TAG = "ha_http";

/* The longest response head read. Home Assistant's is about 250 bytes. */
#define HA_HTTP_HEAD_MAX 768

/* A chunk-size line, with room for extensions nobody sends. */
#define HA_HTTP_CHUNK_LINE_MAX 32

/* ------------------------------------------------------------- the parsers */

/* The value of header `name` in `head`, or NULL. `name` with the colon. The
 * value runs to the end of its line; *len is its length without the CR. */
static const char *header_value(const char *head, const char *name, size_t *len)
{
    size_t      name_len = strlen(name);
    const char *line = strstr(head, "\r\n");

    while (line != NULL)
    {
        line += 2;

        if (strncasecmp(line, name, name_len) == 0)
        {
            const char *v = line + name_len;

            while (*v == ' ' || *v == '\t')
                v++;

            const char *end = strstr(v, "\r\n");

            *len = (end != NULL) ? (size_t)(end - v) : strlen(v);
            return v;
        }

        line = strstr(line, "\r\n");
    }

    return NULL;
}

bool ha_http_parse_head(const char *head, struct ha_http_head_s *out)
{
    memset(out, 0, sizeof(*out));
    out->content_length = -1;

    if (strncmp(head, "HTTP/1.", 7) != 0 || head[8] != ' ' || !isdigit((unsigned char)head[9]))
        return false;

    out->status = atoi(head + 9);

    size_t      len;
    const char *v = header_value(head, "Content-Length:", &len);

    if (v != NULL && isdigit((unsigned char)*v))
        out->content_length = strtoll(v, NULL, 10);

    v = header_value(head, "Transfer-Encoding:", &len);

    /* "chunked" is the last coding when it is there at all (RFC 9112 6.1). */
    if (v != NULL && len >= 7 && strncasecmp(v + len - 7, "chunked", 7) == 0)
        out->chunked = true;

    v = header_value(head, "Content-Type:", &len);

    if (v != NULL)
    {
        size_t n = 0;

        for (size_t i = 0; i < len && n + 1 < sizeof(out->content_type); i++)
        {
            if (v[i] == ';' || v[i] == ' ')
                break;

            out->content_type[n++] = (char)tolower((unsigned char)v[i]);
        }

        out->content_type[n] = '\0';
    }

    return true;
}

bool ha_http_parse_chunk_size(const char *line, uint32_t *size)
{
    if (!isxdigit((unsigned char)line[0]))
        return false;

    uint32_t v = 0;

    for (const char *c = line; isxdigit((unsigned char)*c); c++)
    {
        unsigned d = isdigit((unsigned char)*c) ? (unsigned)(*c - '0')
                                                : (unsigned)(tolower((unsigned char)*c) - 'a' + 10);

        v = v * 16u + d;

        if (v > 16u * 1024u * 1024u)
            return false;
    }

    *size = v;

    return true;
}

/* ------------------------------------------------------------ the socket */

void ha_http_close(struct ha_http_s *http)
{
    if (http->fd >= 0)
        close(http->fd);

    memset(http, 0, sizeof(*http));
    http->fd = -1;
}

static bool send_all(struct ha_http_s *http, const char *p, size_t len)
{
    while (len > 0)
    {
        ssize_t sent = send(http->fd, p, len, MSG_NOSIGNAL);

        if (sent > 0)
        {
            p += sent;
            len -= (size_t)sent;
            continue;
        }

        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        {
            if (ha_tcp_wait(http->fd, true, http->timeout_ms) <= 0)
                return false;

            continue;
        }

        return false;
    }

    return true;
}

/* Make at least one byte available in rx. False on timeout, error or EOF. */
static bool fill(struct ha_http_s *http)
{
    if (http->rx_pos < http->rx_len)
        return true;

    http->rx_pos = 0;
    http->rx_len = 0;

    for (;;)
    {
        ssize_t got = recv(http->fd, http->rx, sizeof(http->rx), 0);

        if (got > 0)
        {
            http->rx_len = (size_t)got;
            return true;
        }

        if (got == 0)
            return false;

        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
            return false;

        if (ha_tcp_wait(http->fd, false, http->timeout_ms) <= 0)
            return false;
    }
}

/* Read one line up to CRLF into `line`, without the CRLF. A longer line is
 * cut short; what does not fit is dropped. False on EOF or timeout. */
static bool read_line(struct ha_http_s *http, char *line, size_t size)
{
    size_t n = 0;

    for (;;)
    {
        if (fill(http) == false)
            return false;

        char c = (char)http->rx[http->rx_pos++];

        if (c == '\n')
            break;

        if (c != '\r' && n + 1 < size)
            line[n++] = c;
    }

    line[n] = '\0';

    return true;
}

bool ha_http_get(struct ha_http_s *http, const char *host, uint16_t port, const char *path,
                 const char *token, const char *accept, uint32_t timeout_ms)
{
    memset(http, 0, sizeof(*http));
    http->timeout_ms = timeout_ms;
    http->fd = ha_tcp_connect(host, port, timeout_ms);

    if (http->fd < 0)
    {
        ESP_LOGW(TAG, "cannot connect to %s:%u", host, (unsigned)port);
        ha_http_close(http);
        return false;
    }

    /* The token is about 180 characters; the path is an entity id and a
     * query of two numbers. */
    char request[512];
    int  len = snprintf(request, sizeof(request),
                        "GET %s HTTP/1.1\r\n"
                        "Host: %s:%u\r\n"
                        "Authorization: Bearer %s\r\n"
                        "Accept: %s\r\n"
                        "Connection: close\r\n"
                        "\r\n",
                        path, host, (unsigned)port, token, accept);

    if (len <= 0 || (size_t)len >= sizeof(request)
        || send_all(http, request, (size_t)len) == false)
    {
        ha_http_close(http);
        return false;
    }

    char   head[HA_HTTP_HEAD_MAX];
    size_t head_len = 0;

    for (;;)
    {
        if (fill(http) == false || head_len >= sizeof(head) - 1)
        {
            ESP_LOGW(TAG, "GET %s: no response head", path);
            ha_http_close(http);
            return false;
        }

        head[head_len++] = (char)http->rx[http->rx_pos++];

        if (head_len >= 4 && memcmp(&head[head_len - 4], "\r\n\r\n", 4) == 0)
            break;
    }

    head[head_len] = '\0';

    if (ha_http_parse_head(head, &http->head) == false)
    {
        ESP_LOGW(TAG, "GET %s: not an HTTP response", path);
        ha_http_close(http);
        return false;
    }

    if (http->head.chunked)
        http->left = 0; /* the first chunk's size is read with the body */
    else if (http->head.content_length >= 0)
        http->left = (uint64_t)http->head.content_length;
    else
        http->left = UINT64_MAX; /* to the end of the connection */

    http->done = (http->head.chunked == false && http->left == 0);

    return true;
}

int ha_http_read(struct ha_http_s *http, void *buf, size_t len)
{
    if (http->fd < 0)
        return -1;

    if (http->done || len == 0)
        return 0;

    if (http->head.chunked && http->left == 0)
    {
        char     line[HA_HTTP_CHUNK_LINE_MAX];
        uint32_t size;

        /* The CRLF after the previous chunk's data, then the size line. */
        if (read_line(http, line, sizeof(line)) == false)
            return -1;

        if (line[0] == '\0' && read_line(http, line, sizeof(line)) == false)
            return -1;

        if (ha_http_parse_chunk_size(line, &size) == false)
        {
            ESP_LOGW(TAG, "broken chunk \"%s\"", line);
            return -1;
        }

        if (size == 0)
        {
            /* The trailer is not read: the connection is closed next. */
            http->done = true;
            return 0;
        }

        http->left = size;
    }

    if (fill(http) == false)
    {
        /* The end of a body without a length is the end of the connection. */
        if (http->head.chunked == false && http->head.content_length < 0)
        {
            http->done = true;
            return 0;
        }

        return -1;
    }

    size_t n = http->rx_len - http->rx_pos;

    if (n > len)
        n = len;
    if ((uint64_t)n > http->left)
        n = (size_t)http->left;

    memcpy(buf, &http->rx[http->rx_pos], n);
    http->rx_pos += n;
    http->left -= n;

    if (http->head.chunked == false && http->left == 0)
        http->done = true;

    return (int)n;
}
