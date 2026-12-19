/* proc.c */
#define _GNU_SOURCE
#include "proc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

#include "timeutil.h"

pid_t proc_spawn(char *const argv[], int in_fd, int *stdin_fd, int *stdout_fd, const char *log_path)
{
    int in_p[2] = {-1, -1}, out_p[2] = {-1, -1};
    pid_t pid;
    if ((stdin_fd && pipe2(in_p, O_CLOEXEC)) || (stdout_fd && pipe2(out_p, O_CLOEXEC)) || (pid = fork()) < 0) {
        int fds[4] = {in_p[0], in_p[1], out_p[0], out_p[1]};
        for (int i = 0; i < 4; i++)
            if (fds[i] >= 0) close(fds[i]);
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0); /* nhóm riêng: Ctrl+C ở terminal không giết ffmpeg đang xuất clip */
        if (stdin_fd) in_fd = in_p[0];
        else if (in_fd < 0) in_fd = open("/dev/null", O_RDONLY); /* không đụng tới terminal (chạy nền "&" vẫn được) */
        dup2(in_fd, STDIN_FILENO);
        if (stdout_fd) dup2(out_p[1], STDOUT_FILENO);
        if (log_path) {
            int fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
            if (fd >= 0) dup2(fd, STDERR_FILENO);
        }
        signal(SIGPIPE, SIG_DFL);
        execvp(argv[0], argv);
        fprintf(stderr, "không chạy được %s\n", argv[0]);
        _exit(127);
    }
    if (stdin_fd) { close(in_p[0]); *stdin_fd = in_p[1]; }
    if (stdout_fd) { close(out_p[1]); *stdout_fd = out_p[0]; }
    return pid;
}

int proc_run(char *const argv[], const char *log_path)
{
    pid_t pid = proc_spawn(argv, -1, NULL, NULL, log_path);
    if (pid < 0) return -1;
    int st;
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int proc_stop(pid_t pid, int sig, double timeout_s)
{
    if (pid <= 0) return -1;
    if (sig) kill(pid, sig);
    int st;
    for (double w = 0; w < timeout_s; w += 0.02) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (r < 0) return -1;
        sleep_ms(20);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    return -1;
}
