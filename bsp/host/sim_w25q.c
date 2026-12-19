/**
 * @file sim_w25q.c
 * @brief Byte-level SPI model of a W25Q32 backed by a memory-mapped file.
 *
 * Implements the subset the driver uses (0x9F, 0x05, 0x06, 0x03, 0x02, 0x20,
 * 0xB9, 0xAB) with real NOR semantics: program only clears bits, wraps inside
 * the 256-byte page, needs WEL, and the chip reports BUSY for a realistic time.
 * Power-cut injection applies half of a program/erase and kills the MCU process.
 */
#include "sim.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define T_PAGE_PROGRAM_MS 1u    /* datasheet typ 0.4 ms, max 3 ms  */
#define T_SECTOR_ERASE_MS 45u   /* datasheet typ 45 ms, max 400 ms */

static sim_shared_t *S;
static uint8_t *s_mem;

static struct {
    bool active;
    uint8_t cmd;
    uint32_t idx;
    uint32_t addr;
    bool wel;
    bool powered_down;
    uint32_t busy_until;
    uint8_t page[256];
    uint32_t page_len;
} st;

int sim_w25q_open(sim_shared_t *shared, const char *path)
{
    S = shared;
    int fd = open(path, O_RDWR);
    if (fd < 0) {
        perror("sim_w25q: open flash file");
        return -1;
    }
    s_mem = mmap(NULL, SIM_FLASH_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (s_mem == MAP_FAILED) {
        perror("sim_w25q: mmap");
        return -1;
    }
    memset(&st, 0, sizeof(st));
    return 0;
}

static bool busy(void)
{
    return (int32_t)(st.busy_until - sim_millis()) > 0;
}

void sim_w25q_select(bool active)
{
    if (active) {
        st.active = true;
        st.idx = 0;
        st.addr = 0;
        st.page_len = 0;
        return;
    }
    if (!st.active) {
        return;
    }
    st.active = false;
    if (st.idx == 0 || busy()) {
        return;                  /* busy chip ignores everything but RDSR */
    }

    switch (st.cmd) {
    case 0x06:
        st.wel = true;
        break;
    case 0xB9:
        st.powered_down = true;
        break;
    case 0xAB:
        st.powered_down = false;
        break;
    case 0x02:
        if (st.wel && st.idx >= 4) {
            uint32_t base = st.addr & ~0xFFu;
            uint32_t n = st.page_len;
            if (S->flash_cut_write) {
                S->flash_cut_write = 0;
                n /= 2;
                for (uint32_t i = 0; i < n; i++) {
                    s_mem[base + ((st.addr + i) & 0xFFu)] &= st.page[i];
                }
                fprintf(stderr, "[flash] *** POWER CUT during page program @0x%06X (%u/%u bytes) ***\n",
                        (unsigned)st.addr, (unsigned)n, (unsigned)st.page_len);
                _exit(SIM_EXIT_POWER_CUT);
            }
            for (uint32_t i = 0; i < n; i++) {
                s_mem[base + ((st.addr + i) & 0xFFu)] &= st.page[i];
            }
            st.busy_until = sim_millis() + T_PAGE_PROGRAM_MS;
        }
        st.wel = false;
        break;
    case 0x20:
        if (st.wel && st.idx >= 4) {
            uint32_t base = st.addr & ~0xFFFu;
            if (S->flash_cut_erase) {
                S->flash_cut_erase = 0;
                memset(&s_mem[base], 0xFF, 2048);
                fprintf(stderr, "[flash] *** POWER CUT during sector erase @0x%06X ***\n", (unsigned)base);
                _exit(SIM_EXIT_POWER_CUT);
            }
            memset(&s_mem[base], 0xFF, 4096);
            st.busy_until = sim_millis() + T_SECTOR_ERASE_MS;
        }
        st.wel = false;
        break;
    default:
        break;
    }
}

uint8_t sim_w25q_xfer_byte(uint8_t in)
{
    uint8_t out = 0xFF;
    if (!st.active) {
        return out;
    }
    uint32_t i = st.idx++;

    if (i == 0) {
        st.cmd = in;
        return out;
    }
    if (st.powered_down && st.cmd != 0xAB) {
        return out;
    }

    switch (st.cmd) {
    case 0x9F: {
        static const uint8_t id[3] = { 0xEF, 0x40, 0x16 };
        out = (i <= 3) ? id[i - 1] : 0xFF;
        break;
    }
    case 0x05:
        out = (uint8_t)((busy() ? 0x01 : 0x00) | (st.wel ? 0x02 : 0x00));
        break;
    case 0x03:
        if (i <= 3) {
            st.addr = (st.addr << 8) | in;
        } else if (!busy()) {
            out = s_mem[st.addr % SIM_FLASH_SIZE];
            st.addr++;
        }
        break;
    case 0x02:
        if (i <= 3) {
            st.addr = (st.addr << 8) | in;
        } else if (st.page_len < sizeof(st.page)) {
            st.page[st.page_len++] = in;
        }
        break;
    case 0x20:
        if (i <= 3) {
            st.addr = (st.addr << 8) | in;
        }
        break;
    default:
        break;
    }
    return out;
}
