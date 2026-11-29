# terminal_control

Small POSIX C library for creating a pseudo-terminal, spawning a child on its
slave side, pumping I/O between the PTY and arbitrary fds, and mutating the
terminal (window size, raw mode). Extracted from KeyExpand's PTY subsystem and
hardened: validated `termios`/`TIOCGWINSZ`, `O_CLOEXEC`, EOF/HUP handling,
partial-write retries and `_exit()` in the child error paths.

## Build

```sh
make            # libterminal_control.a
make test       # echo, stdin-EOF (no busy spin), resize, raw/restore
```

## API

```c
#include "terminal_control.h"

tc_pty pty;
tc_pty_options opts = {0};          /* inherit stdin's termios/winsize if TTY */
tc_pty_open(&pty, &opts);
char* argv[] = {"bash", NULL};
tc_pty_spawn(&pty, argv);

tc_pump_config cfg = {
    .input_fd = STDIN_FILENO,
    .output_fd = STDOUT_FILENO,
    .timeout_ms = 100,
    .on_input = my_expansion_hook,   /* optional: bytes forwarded to the child */
    .on_output = NULL,               /* optional: bytes coming from the child */
};
int status = tc_pty_pump(&pty, &cfg); /* exit status, TC_PUMP_EOF or TC_PUMP_ERROR */

tc_pty_resize(&pty, &new_winsize);
tc_tty_raw(fd, &saved);
tc_tty_restore(fd, &saved);
tc_pty_kill(&pty);
tc_pty_close(&pty);
```

`tc_pty_pump()` writes raw input to the master **before** calling `on_input`, so
a caller can append control sequences (e.g. keybind expansions) with
`tc_write_all(pty.master, ...)`. When stdin reaches EOF it stops polling that fd
instead of spinning; when the master returns EIO it stops reading it. `SIGWINCH`
can drive `tc_pty_resize()` from a handler or from the main loop.

## License

GPLv3 (same as KeyExpand).
