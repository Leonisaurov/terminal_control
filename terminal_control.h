#ifndef TERMINAL_CONTROL_H
#define TERMINAL_CONTROL_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <termios.h>

typedef struct {
    int master;
    int slave;
    pid_t child;
    bool input_closed;
    bool output_closed;
} tc_pty;

typedef struct {
    const struct termios* termios; /* NULL: inherit stdin when it is a TTY */
    const struct winsize* winsize; /* NULL: inherit stdin, else 24x80 */
    bool raw_slave;                /* cfmakeraw() on the slave */
} tc_pty_options;

#define TC_PUMP_ERROR (-1)
#define TC_PUMP_EOF (-2) /* both streams closed, child still alive */

typedef struct {
    int input_fd;
    int output_fd;
    int timeout_ms;
    void (*on_output)(const char* data, size_t len, void* ctx);
    void (*on_input)(const char* data, size_t len, void* ctx);
    void* context;
} tc_pump_config;

int tc_pty_open(tc_pty* pty, const tc_pty_options* opts);
int tc_pty_spawn(tc_pty* pty, char* const argv[]);

/* Returns child exit status, TC_PUMP_ERROR or TC_PUMP_EOF. */
int tc_pty_pump(tc_pty* pty, const tc_pump_config* cfg);

int tc_pty_resize(tc_pty* pty, const struct winsize* win);
int tc_pty_wait(tc_pty* pty, int* status);
void tc_pty_kill(tc_pty* pty);
void tc_pty_close(tc_pty* pty);

ssize_t tc_write_all(int fd, const void* data, size_t len);
int tc_tty_raw(int fd, struct termios* saved);
int tc_tty_restore(int fd, const struct termios* saved);

#endif
