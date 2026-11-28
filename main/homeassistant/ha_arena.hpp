/**
 * @file ha_arena.hpp
 *
 * The JSON pool of the Home Assistant connector: a bump allocator for
 * ArduinoJson over the part of the work buffer that a page does not use.
 * Blocks are freed all at once, by begin(). The newest block can grow,
 * shrink and be freed in place.
 *
 * Each block keeps its size in a header word in front of it. ArduinoJson
 * shrinks a string's buffer with reallocate() when it stores the string
 * (StringBuilder::save()), and it treats a failed shrink as impossible: it
 * stores the returned pointer unchecked. Without the size, an older block
 * could only be "shrunk" by a copy into a new block, which fails when the pool
 * is full, and a view with many cards then crashed the panel instead of
 * failing with NoMemory. With the size, a shrink never allocates and never
 * fails, and a grow of an older block copies exactly the old contents.
 *
 * Blocks are aligned to a pointer's size: 4 bytes on the ESP32, which is what
 * its malloc() gives ArduinoJson elsewhere, and 8 on a 64-bit host.
 */
#ifndef HA_ARENA_HPP
#define HA_ARENA_HPP

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <ArduinoJson.h>

class HaArena : public ArduinoJson::Allocator
{
  public:
    static constexpr size_t ALIGN = sizeof(void *);
    static constexpr size_t HEADER = sizeof(size_t);

    static_assert(HEADER == ALIGN, "the header keeps the blocks aligned");

    /* Start a new pool at `mem` (aligned to ALIGN) of `size` bytes. Forgets
     * every block of the previous pool. */
    void begin(void *mem, size_t size)
    {
        base = (uint8_t *)mem;
        cap = size;
        used = 0;
        high = 0;
        last = NULL;
    }

    void *allocate(size_t size) override
    {
        /* Before round_up(), which wraps to 0 near SIZE_MAX. */
        if (size > cap)
            return NULL;

        size = round_up(size);

        if (size > cap || used + HEADER > cap - size)
            return NULL;

        uint8_t *block = base + used + HEADER;

        set_size(block, size);
        used += HEADER + size;
        last = block;
        note_high();

        return block;
    }

    void deallocate(void *ptr) override
    {
        if (ptr != NULL && ptr == last)
        {
            used -= HEADER + size_of(last);
            last = NULL;
        }
    }

    void *reallocate(void *ptr, size_t size) override
    {
        if (ptr == NULL)
            return allocate(size);

        if (size > cap)
            return NULL;

        uint8_t *block = (uint8_t *)ptr;
        size_t   old = size_of(block);

        size = round_up(size);

        if (size <= old)
        {
            /* In place. The newest block gives the rest back. */
            if (block == last)
                used -= old - size;

            set_size(block, size);

            return block;
        }

        if (block == last)
        {
            if (size - old > cap - used)
                return NULL;

            used += size - old;
            set_size(block, size);
            note_high();

            return block;
        }

        void *fresh = allocate(size);

        if (fresh != NULL)
            memcpy(fresh, block, old);

        return fresh;
    }

    /* The most the pool held since begin(), headers included. */
    size_t peak() const { return high; }

    /* The most any pool held since reset_max(), across begin() calls: a page
     * load parses each view and the states into a fresh pool, and its log
     * line reports how close the largest of them came to the pool's size. */
    void   reset_max() { max_high = 0; }
    size_t max_peak() const { return max_high; }

  private:
    static size_t round_up(size_t size) { return (size + ALIGN - 1u) & ~(ALIGN - 1u); }

    static size_t size_of(const uint8_t *block)
    {
        size_t size;

        memcpy(&size, block - HEADER, sizeof(size));
        return size;
    }

    static void set_size(uint8_t *block, size_t size) { memcpy(block - HEADER, &size, sizeof(size)); }

    void note_high()
    {
        if (used > high)
            high = used;
        if (high > max_high)
            max_high = high;
    }

    uint8_t *base = NULL;
    size_t   cap = 0;
    size_t   used = 0;
    size_t   high = 0;
    size_t   max_high = 0;
    uint8_t *last = NULL;
};

#endif /* HA_ARENA_HPP */
