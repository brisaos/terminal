#include "pty.hpp"

#include <errno.h>
#include <fcntl.h>
#include <pty.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace term {

PtyProcess::PtyProcess() : master_fd_(-1), child_pid_(-1), exited_(false), exit_code_(0) {}

PtyProcess::~PtyProcess() {
    terminate();
}

bool PtyProcess::spawn(const char *const argv[], int32_t cols, int32_t rows, int32_t px_w,
                       int32_t px_h) {
    terminate();
    exited_ = false;
    exit_code_ = 0;

    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    ws.ws_col = static_cast<unsigned short>(cols > 0 ? cols : 80);
    ws.ws_row = static_cast<unsigned short>(rows > 0 ? rows : 24);
    ws.ws_xpixel = static_cast<unsigned short>(px_w > 0 ? px_w : 0);
    ws.ws_ypixel = static_cast<unsigned short>(px_h > 0 ? px_h : 0);

    int master = -1;
    int slave = -1;
    if (openpty(&master, &slave, nullptr, nullptr, &ws) < 0) {
        return false;
    }

    int mflags = fcntl(master, F_GETFD, 0);
    if (mflags >= 0) {
        fcntl(master, F_SETFD, mflags | FD_CLOEXEC);
    }
    int sflags = fcntl(slave, F_GETFD, 0);
    if (sflags >= 0) {
        fcntl(slave, F_SETFD, sflags | FD_CLOEXEC);
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(master);
        close(slave);
        return false;
    }

    if (pid == 0) {
        close(master);

        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGCHLD, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);

        if (setsid() < 0) {
            _exit(127);
        }
        if (ioctl(slave, TIOCSCTTY, 0) < 0) {
            _exit(127);
        }

        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        dup2(slave, STDERR_FILENO);
        if (slave > STDERR_FILENO) {
            close(slave);
        }

        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);

        if (argv && argv[0]) {
            execvp(argv[0], const_cast<char *const *>(argv));
        } else {
            const char *shell = getenv("SHELL");
            if (!shell || !shell[0]) {
                shell = "/bin/sh";
            }
            const char *default_argv[2] = {shell, nullptr};
            execvp(shell, const_cast<char *const *>(default_argv));
        }
        _exit(127);
    }

    close(slave);
    int fl = fcntl(master, F_GETFL, 0);
    if (fl >= 0) {
        fcntl(master, F_SETFL, fl | O_NONBLOCK);
    }

    master_fd_ = master;
    child_pid_ = pid;
    return true;
}

bool PtyProcess::set_window_size(int32_t cols, int32_t rows, int32_t px_w, int32_t px_h) {
    if (master_fd_ < 0) {
        return false;
    }
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    ws.ws_col = static_cast<unsigned short>(cols > 0 ? cols : 80);
    ws.ws_row = static_cast<unsigned short>(rows > 0 ? rows : 24);
    ws.ws_xpixel = static_cast<unsigned short>(px_w > 0 ? px_w : 0);
    ws.ws_ypixel = static_cast<unsigned short>(px_h > 0 ? px_h : 0);
    return ioctl(master_fd_, TIOCSWINSZ, &ws) == 0;
}

ssize_t PtyProcess::read_chunk(char *buf, size_t cap) {
    if (master_fd_ < 0 || !buf || cap == 0) {
        return -1;
    }
    return read(master_fd_, buf, cap);
}

bool PtyProcess::write_all(const char *data, size_t len) {
    if (master_fd_ < 0 || !data || len == 0) {
        return false;
    }
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(master_fd_, data + sent, len - sent);
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            /* Brief retry if kernel PTY buffer is momentarily full. */
            usleep(1000);
        } else {
            return false;
        }
    }
    return true;
}

bool PtyProcess::poll_exit() {
    if (child_pid_ <= 0) {
        return exited_;
    }
    int status = 0;
    pid_t r = waitpid(child_pid_, &status, WNOHANG);
    if (r == child_pid_) {
        exited_ = true;
        if (WIFEXITED(status)) {
            exit_code_ = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            exit_code_ = 128 + WTERMSIG(status);
        }
        child_pid_ = -1;
        return true;
    }
    return false;
}

void PtyProcess::close_master() {
    if (master_fd_ >= 0) {
        close(master_fd_);
        master_fd_ = -1;
    }
}

void PtyProcess::terminate() {
    close_master();
    if (child_pid_ > 0) {
        kill(child_pid_, SIGHUP);
        int status = 0;
        for (int i = 0; i < 10; i++) {
            pid_t r = waitpid(child_pid_, &status, WNOHANG);
            if (r == child_pid_) {
                child_pid_ = -1;
                exited_ = true;
                return;
            }
            usleep(5000);
        }
        kill(child_pid_, SIGKILL);
        waitpid(child_pid_, &status, 0);
        child_pid_ = -1;
        exited_ = true;
    }
}

} // namespace term
