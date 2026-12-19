/* proc.h – chạy tiến trình con (rpicam-vid, ffmpeg) bằng fork/exec, nối ống (pipe) stdin/stdout */
#ifndef PROC_H
#define PROC_H

#include <sys/types.h>

/* argv kết thúc bằng NULL. Ba cách nối stdin của con:
     stdin_fd != NULL : tạo ống mới, *stdin_fd = đầu ghi phía cha
     in_fd >= 0       : dùng in_fd có sẵn (nối đầu ra của một tiến trình con khác)
     còn lại          : stdin rỗng (/dev/null)
   stdout_fd != NULL: tạo ống, *stdout_fd = đầu đọc phía cha.
   Con nằm trong nhóm tiến trình riêng nên không nhận Ctrl+C; bên cha tự dừng con bằng proc_stop().
   stderr của con: ghi vào file log_path (NULL = giữ nguyên). Trả pid, -1 nếu lỗi. */
pid_t proc_spawn(char *const argv[], int in_fd, int *stdin_fd, int *stdout_fd, const char *log_path);
/* chạy và chờ xong; trả mã thoát (0 = thành công), -1 nếu lỗi */
int proc_run(char *const argv[], const char *log_path);
/* gửi sig, chờ tối đa timeout_s, quá thì SIGKILL; trả mã thoát */
int proc_stop(pid_t pid, int sig, double timeout_s);

#endif
