/**
 * @file ha_http.h
 *
 * One HTTP GET to Home Assistant, for a camera's or an image entity's
 * picture, read as a byte stream.
 *
 * Everything else goes over the WebSocket, but a picture does not: the
 * WebSocket API has no message that sends one, and the frontend fetches it
 * from /api/camera_proxy/<entity> or /api/image_proxy/<entity>. Both accept
 * the long-lived access token as a bearer token, which is what this sends.
 *
 * A new TCP connection per picture, closed after it ("Connection: close"):
 * a picture is fetched every few seconds at most, and a kept-alive second
 * connection would hold lwIP buffers between them for nothing.
 *
 * The body is read as it arrives, with either framing Home Assistant may
 * use: Content-Length, or chunked. The socket is non-blocking and every wait
 * is a select(), for the reason ha_ws.h gives.
 *
 * The parsers of the response head and of a chunk-size line are pure, so the
 * host tests reach them.
 */
#ifndef HA_HTTP_H
#define HA_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the response head says. */
struct ha_http_head_s
{
    int     status;          /* 200, 401, ...; 0 for a head that did not parse */
    int64_t content_length;  /* -1 when the head has none */
    bool    chunked;         /* Transfer-Encoding: chunked */
    char    content_type[32]; /* lower case, without parameters; "" for none */
};

/**
 * Parse a response head, from the status line up to and with or without the
 * blank line.
 *
 * @return false if the status line is not HTTP/1.x with a status code
 */
bool ha_http_parse_head(const char *head, struct ha_http_head_s *out);

/**
 * Parse the size of a chunk from its line ("1a2b", "1a2b;ext=1"), without
 * the CRLF.
 *
 * @return false for a line that does not start with a hex digit, or a size
 *   over 16 MB, which no picture is
 */
bool ha_http_parse_chunk_size(const char *line, uint32_t *size);

/* One request. All fields are private to ha_http.c. */
struct ha_http_s
{
    int      fd;
    uint32_t timeout_ms;
    struct ha_http_head_s head;
    uint64_t left;       /* of the body, or of the current chunk */
    bool     done;       /* the body is over */
    uint8_t  rx[256];
    size_t   rx_pos;
    size_t   rx_len;
};

/**
 * Connect to `host`:`port`, send GET `path` with `token` as the bearer token
 * and `accept` as the Accept header, and read the response head.
 *
 * @param timeout_ms for the connect, and for every wait after it
 * @return true when the head was read; the status may still be an error, see
 *   `http->head`. False on a failed connection; it is closed then.
 */
bool ha_http_get(struct ha_http_s *http, const char *host, uint16_t port, const char *path,
                 const char *token, const char *accept, uint32_t timeout_ms);

/**
 * Read up to `len` bytes of the body.
 *
 * @return the bytes read, 0 at the end of the body, -1 on a failure (a
 *   timeout, a broken chunk); the connection stays open until ha_http_close()
 */
int ha_http_read(struct ha_http_s *http, void *buf, size_t len);

/** Close the connection. Idempotent. */
void ha_http_close(struct ha_http_s *http);

#ifdef __cplusplus
}
#endif

#endif /* HA_HTTP_H */
