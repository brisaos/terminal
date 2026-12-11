#ifndef BRISA_TERMINAL_PTY_HPP
#define BRISA_TERMINAL_PTY_HPP

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

namespace term {

/* Manages a child process attached to a Linux pseudo-terminal (PTY). */
class PtyProcess {
  public:
    PtyProcess();
    ~PtyProcess();

    PtyProcess(const PtyProcess &) = delete;
    PtyProcess &operator=(const PtyProcess &) = delete;

    /* Forks and execs command (nullptr -> $SHELL or /bin/sh) under a new PTY. */
    bool spawn(const char *const argv[], int32_t cols, int32_t rows, int32_t px_w, int32_t px_h);

    int master_fd() const { return master_fd_; }
    pid_t child_pid() const { return child_pid_; }
    bool running() const { return master_fd_ >= 0 && !exited_; }
    bool exited() const { return exited_; }
    int exit_code() const { return exit_code_; }

    bool set_window_size(int32_t cols, int32_t rows, int32_t px_w, int32_t px_h);
    ssize_t read_chunk(char *buf, size_t cap);
    bool write_all(const char *data, size_t len);

    /* Non-blocking waitpid check; returns true if child exited. */
    bool poll_exit();
    void terminate();
    void close_master();

  private:
    int master_fd_;
    pid_t child_pid_;
    bool exited_;
    int exit_code_;
};

} // namespace term

#endif
