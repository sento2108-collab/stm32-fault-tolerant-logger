/**
 * @file sim_board.c
 * @brief The simulated board: power supply, UART pty, flash chip, fault console.
 *
 * Usage:  logger_sim [--flash FILE] [--link PATH] [--fresh]
 *
 * Prints "PTY <device>" on stdout; open that device at any baud rate (it is a
 * pseudo-terminal) with tools/logger_cli.py. Commands typed on stdin inject
 * faults; type "help".
 */
#define _DARWIN_C_SOURCE
#define _GNU_SOURCE
#include "sim.h"
#include "bsp.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_quit;
static pid_t g_mcu = -1;

static void on_term(int sig)
{
    (void)sig;
    g_quit = 1;
}

static const char *cause_name(int c)
{
    static const char *n[] = { "POWER_ON", "PIN", "SOFTWARE", "IWDG", "WWDG", "LOW_POWER", "UNKNOWN" };
    return (c >= 0 && c <= RESET_UNKNOWN) ? n[c] : "?";
}

static int ensure_flash_file(const char *path, int fresh)
{
    struct stat sb;
    if (!fresh && stat(path, &sb) == 0 && sb.st_size == (off_t)SIM_FLASH_SIZE) {
        return 0;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror("flash file");
        return -1;
    }
    static uint8_t blank[4096];
    memset(blank, 0xFF, sizeof(blank));               /* factory state: erased */
    for (unsigned i = 0; i < SIM_FLASH_SIZE / sizeof(blank); i++) {
        fwrite(blank, 1, sizeof(blank), f);
    }
    fclose(f);
    fprintf(stderr, "[board] created blank 4 MB flash image %s\n", path);
    return 0;
}

static int open_pty(int *slave_fd, char *name, size_t name_len)
{
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0 || grantpt(m) != 0 || unlockpt(m) != 0) {
        perror("pty");
        return -1;
    }
    const char *sn = ptsname(m);
    if (!sn) {
        return -1;
    }
    snprintf(name, name_len, "%s", sn);
    /* Keep one slave fd open: the pty stays alive while no client is attached. */
    *slave_fd = open(sn, O_RDWR | O_NOCTTY);
    struct termios tio;
    if (*slave_fd >= 0 && tcgetattr(*slave_fd, &tio) == 0) {
        cfmakeraw(&tio);
        tcsetattr(*slave_fd, TCSANOW, &tio);
    }
    fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
    return m;
}

static void randomise_sram(sim_shared_t *sh)
{
    for (int i = 0; i < SIM_NOINIT_SIZE; i++) {
        sh->noinit[i] = (uint8_t)rand();
    }
}

static void help(void)
{
    fprintf(stderr,
            "[board] commands:\n"
            "  power-cycle        cut and restore power (SRAM lost)\n"
            "  cut-write          brown-out in the middle of the next flash page program\n"
            "  cut-erase          brown-out in the middle of the next sector erase\n"
            "  sda-stuck [n]      SHT31 holds SDA low until n SCL clocks (default 5, 99 = forever)\n"
            "  sda-release        release a stuck SDA line\n"
            "  sht-crc [n]        corrupt the CRC of the next n readings (default 3)\n"
            "  sht-absent on|off  unplug / replug the sensor\n"
            "  quit\n");
}

static void handle_command(char *line, sim_shared_t *sh)
{
    char cmd[32] = { 0 }, arg[32] = { 0 };
    if (sscanf(line, "%31s %31s", cmd, arg) < 1) {
        return;
    }
    if (!strcmp(cmd, "power-cycle")) {
        fprintf(stderr, "[board] power cycle\n");
        if (g_mcu > 0) {
            kill(g_mcu, SIGKILL);
        }
    } else if (!strcmp(cmd, "cut-write")) {
        sh->flash_cut_write = 1;
        fprintf(stderr, "[board] armed: power cut during next page program\n");
    } else if (!strcmp(cmd, "cut-erase")) {
        sh->flash_cut_erase = 1;
        fprintf(stderr, "[board] armed: power cut during next sector erase\n");
    } else if (!strcmp(cmd, "sda-stuck")) {
        sh->sda_stuck_clocks = arg[0] ? atoi(arg) : 5;
        fprintf(stderr, "[board] SHT31 now holds SDA low (%d clocks)\n", sh->sda_stuck_clocks);
    } else if (!strcmp(cmd, "sda-release")) {
        sh->sda_stuck_clocks = 0;
        fprintf(stderr, "[board] SDA released\n");
    } else if (!strcmp(cmd, "sht-crc")) {
        sh->sht_crc_errors = arg[0] ? atoi(arg) : 3;
        fprintf(stderr, "[board] next %d SHT31 readings get a bad CRC\n", sh->sht_crc_errors);
    } else if (!strcmp(cmd, "sht-absent")) {
        sh->sht_absent = !strcmp(arg, "on");
        fprintf(stderr, "[board] SHT31 %s\n", sh->sht_absent ? "unplugged" : "plugged in");
    } else if (!strcmp(cmd, "quit")) {
        g_quit = 1;
    } else {
        help();
    }
}

int main(int argc, char **argv)
{
    const char *flash_path = "sim_flash.bin";
    const char *link_path = NULL;
    int fresh = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--flash") && i + 1 < argc) {
            flash_path = argv[++i];
        } else if (!strcmp(argv[i], "--link") && i + 1 < argc) {
            link_path = argv[++i];
        } else if (!strcmp(argv[i], "--fresh")) {
            fresh = 1;
        } else {
            fprintf(stderr, "usage: %s [--flash FILE] [--link PATH] [--fresh]\n", argv[0]);
            return 2;
        }
    }
    srand((unsigned)time(NULL));
    signal(SIGINT, on_term);
    signal(SIGTERM, on_term);
    signal(SIGPIPE, SIG_IGN);

    if (ensure_flash_file(flash_path, fresh) != 0) {
        return 1;
    }

    sim_shared_t *sh = mmap(NULL, sizeof(sim_shared_t), PROT_READ | PROT_WRITE,
                            MAP_SHARED | MAP_ANON, -1, 0);
    if (sh == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    memset(sh, 0, sizeof(*sh));
    randomise_sram(sh);
    sh->reset_cause = RESET_POWER_ON;

    int slave_fd;
    char pty_name[128];
    int master = open_pty(&slave_fd, pty_name, sizeof(pty_name));
    if (master < 0) {
        return 1;
    }
    if (link_path) {
        unlink(link_path);
        if (symlink(pty_name, link_path) != 0) {
            perror("symlink");
        }
    }
    printf("PTY %s\n", pty_name);
    fflush(stdout);
    fprintf(stderr, "[board] STM32F103 logger simulator, UART on %s (type 'help')\n", pty_name);

    bool stdin_open = true;
    unsigned boots = 0;

    while (!g_quit) {
        boots++;
        fprintf(stderr, "[board] ---- boot #%u, reset cause %s ----\n", boots, cause_name(sh->reset_cause));
        g_mcu = fork();
        if (g_mcu == 0) {
            signal(SIGINT, SIG_DFL);
            signal(SIGTERM, SIG_DFL);
            sim_mcu_run(sh, master, flash_path);   /* never returns */
        }
        if (g_mcu < 0) {
            perror("fork");
            return 1;
        }

        int status = 0;
        for (;;) {
            pid_t r = waitpid(g_mcu, &status, WNOHANG);
            if (r == g_mcu) {
                break;
            }
            if (g_quit) {
                kill(g_mcu, SIGKILL);
                waitpid(g_mcu, &status, 0);
                break;
            }
            struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN };
            if (stdin_open && poll(&pfd, 1, 50) > 0) {
                char line[128];
                if (fgets(line, sizeof(line), stdin)) {
                    handle_command(line, sh);
                } else {
                    stdin_open = false;            /* no console attached */
                }
            } else if (!stdin_open) {
                usleep(50000);
            }
        }
        if (g_quit) {
            break;
        }

        int next = RESET_POWER_ON;
        bool power_lost = false;
        if (WIFEXITED(status)) {
            switch (WEXITSTATUS(status)) {
            case SIM_EXIT_SOFT_RESET: next = RESET_SOFTWARE; break;
            case SIM_EXIT_IWDG:       next = RESET_IWDG; break;
            case SIM_EXIT_POWER_CUT:  power_lost = true; break;
            default:
                fprintf(stderr, "[board] MCU exited with code %d -> power cycle\n", WEXITSTATUS(status));
                power_lost = true;
                break;
            }
        } else {
            if (WTERMSIG(status) != SIGKILL) {
                fprintf(stderr, "[board] MCU crashed (signal %d) -> power cycle\n", WTERMSIG(status));
            }
            power_lost = true;
        }
        if (power_lost) {
            randomise_sram(sh);
            usleep(200000);                         /* supply decays */
        }
        sh->reset_cause = next;
    }

    if (link_path) {
        unlink(link_path);
    }
    fprintf(stderr, "[board] bye\n");
    return 0;
}
