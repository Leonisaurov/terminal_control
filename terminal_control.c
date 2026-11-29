#define _GNU_SOURCE

#include "terminal_control.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

ssize_t tc_write_all(int fd, const void* data, size_t len) {
    const char* bytes = data;
    size_t offset = 0;

    while (offset < len) {
        ssize_t written = write(fd, bytes + offset, len - offset);
        if (written > 0) {
            offset += (size_t)written;
            continue;
        }
        if (written == -1 && errno == EINTR) continue;
        return -1;
    }
    return (ssize_t)len;
}

int tc_tty_raw(int fd, struct termios* saved) {
    if (!isatty(fd) || saved == NULL) return -1;
    if (tcgetattr(fd, saved) == -1) return -1;

    struct termios raw = *saved;
    cfmakeraw(&raw);
    if (tcsetattr(fd, TCSANOW, &raw) == -1) return -1;
    return 0;
}

int tc_tty_restore(int fd, const struct termios* saved) {
    if (saved == NULL) return -1;
    return tcsetattr(fd, TCSANOW, saved);
}

int tc_pty_open(tc_pty* pty, const tc_pty_options* opts) {
    if (pty == NULL) return -1;
    memset(pty, 0, sizeof(*pty));
    pty->master = -1;
    pty->slave = -1;
    pty->child = -1;

    struct winsize win;
    if (opts != NULL && opts->winsize != NULL) {
        win = *opts->winsize;
    } else if (ioctl(STDIN_FILENO, TIOCGWINSZ, &win) == -1) {
        memset(&win, 0, sizeof(win));
        win.ws_row = 24;
        win.ws_col = 80;
    }

    struct termios slave_termios;
    bool have_termios = false;
    if (opts != NULL && opts->termios != NULL) {
        slave_termios = *opts->termios;
        have_termios = true;
    } else if (isatty(STDIN_FILENO) &&
               tcgetattr(STDIN_FILENO, &slave_termios) == 0) {
        have_termios = true;
    }

    // posix_openpt is the POSIX replacement for openpty(). O_CLOEXEC keeps
    // both ends out of an exec'd child that did not explicitly dup them.
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master == -1) return -1;
    if (grantpt(master) == -1 || unlockpt(master) == -1) {
        close(master);
        return -1;
    }

    const char* slave_name = ptsname(master);
    if (slave_name == NULL) {
        close(master);
        return -1;
    }

    int slave = open(slave_name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (slave == -1) {
        close(master);
        return -1;
    }

    if (have_termios) {
        struct termios desired = slave_termios;
        if (opts != NULL && opts->raw_slave) cfmakeraw(&desired);
        if (tcsetattr(slave, TCSANOW, &desired) == -1) goto fail;
    }
    if (ioctl(slave, TIOCSWINSZ, &win) == -1) goto fail;

    pty->master = master;
    pty->slave = slave;
    return 0;

fail:
    close(slave);
    close(master);
    return -1;
}

int tc_pty_spawn(tc_pty* pty, char* const argv[]) {
    if (pty == NULL || pty->master == -1 || pty->slave == -1 ||
        argv == NULL || argv[0] == NULL) {
        return -1;
    }

    pid_t pid = fork();
    if (pid == -1) return -1;

    if (pid == 0) {
        dup2(pty->slave, STDIN_FILENO);
        dup2(pty->slave, STDOUT_FILENO);
        dup2(pty->slave, STDERR_FILENO);

        if (setsid() == -1) {
            perror("setsid");
            _exit(127);
        }
#ifdef TIOCSCTTY
        ioctl(pty->slave, TIOCSCTTY, 0);
#endif
        close(pty->master);
        if (pty->slave > STDERR_FILENO) close(pty->slave);

        execvp(argv[0], argv);
        perror("execvp");
        _exit(127);
    }

    pty->child = pid;
    close(pty->slave);
    pty->slave = -1;
    return 0;
}

int tc_pty_pump(tc_pty* pty, const tc_pump_config* cfg) {
    if (pty == NULL || cfg == NULL || pty->master == -1) return TC_PUMP_ERROR;

    char buffer[4096];
    bool input_closed = pty->input_closed;
    bool output_closed = pty->output_closed;

    for (;;) {
        int status;
        pid_t reaped = waitpid(pty->child, &status, WNOHANG);
        if (reaped == pty->child) {
            pty->input_closed = input_closed;
            pty->output_closed = output_closed;
            pty->child = -1;
            return WIFEXITED(status) ? WEXITSTATUS(status)
                                     : 128 + WTERMSIG(status);
        }
        if (reaped == -1 && errno != EINTR) return TC_PUMP_ERROR;

        struct pollfd fds[2];
        fds[0].fd = output_closed ? -1 : pty->master;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = input_closed ? -1 : cfg->input_fd;
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        int timeout = cfg->timeout_ms > 0 ? cfg->timeout_ms : 1000;
        int ret = poll(fds, 2, timeout);
        if (ret == -1) {
            if (errno == EINTR) continue;
            return TC_PUMP_ERROR;
        }

        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
            ssize_t n = read(pty->master, buffer, sizeof(buffer));
            if (n > 0) {
                if (tc_write_all(cfg->output_fd, buffer, (size_t)n) == -1) {
                    output_closed = true;
                } else if (cfg->on_output != NULL) {
                    cfg->on_output(buffer, (size_t)n, cfg->context);
                }
            } else if (n == 0 || (n < 0 && errno != EINTR)) {
                output_closed = true;  // EIO when the child closes the slave
            }
        }

        if (fds[1].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
            ssize_t n = read(cfg->input_fd, buffer, sizeof(buffer));
            if (n > 0) {
                if (tc_write_all(pty->master, buffer, (size_t)n) == -1) {
                    output_closed = true;
                } else if (cfg->on_input != NULL) {
                    cfg->on_input(buffer, (size_t)n, cfg->context);
                }
            } else {
                input_closed = true;
            }
        }

        if (input_closed && output_closed) {
            // Keep waiting for the child; a closed master does not mean the
            // child has exited yet.
            pty->input_closed = input_closed;
            pty->output_closed = output_closed;
        }
    }
}

int tc_pty_resize(tc_pty* pty, const struct winsize* win) {
    if (pty == NULL || win == NULL || pty->master == -1) return -1;
    return ioctl(pty->master, TIOCSWINSZ, win);
}

int tc_pty_wait(tc_pty* pty, int* status) {
    if (pty == NULL || pty->child <= 0) return -1;
    if (waitpid(pty->child, status, 0) != pty->child) return -1;
    pty->child = -1;
    return 0;
}

void tc_pty_kill(tc_pty* pty) {
    if (pty == NULL || pty->child <= 0) return;
    kill(pty->child, SIGHUP);
    kill(pty->child, SIGTERM);
    kill(pty->child, SIGKILL);
}

void tc_pty_close(tc_pty* pty) {
    if (pty == NULL) return;
    if (pty->master != -1) close(pty->master);
    if (pty->slave != -1) close(pty->slave);
    pty->master = -1;
    pty->slave = -1;
}
