/* exporter.c – xem exporter.h */
#include "exporter.h"

#include <stdio.h>
#include <time.h>

#include "proc.h"

int exporter_to_mp4(const char *stem, int fps, const char *log_path)
{
    char in[512], out[512], tmp[512], fr[16];
    snprintf(in, sizeof in, "%s.h264", stem);
    snprintf(out, sizeof out, "%s.mp4", stem);
    snprintf(tmp, sizeof tmp, "%s.tmp.mp4", stem);
    snprintf(fr, sizeof fr, "%d", fps);
    char *argv[] = {"ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-fflags", "+genpts",
                    "-framerate", fr, "-f", "h264", "-i", in,
                    "-c", "copy", "-movflags", "+faststart", tmp, NULL};
    int r = proc_run(argv, log_path);
    if (r == 0) rename(tmp, out); /* đổi tên một lần: trang web không bao giờ thấy file dở */
    else remove(tmp);
    return r;
}

int exporter_gpx(const char *stem, const telem_t *tel, int n_tel)
{
    int valid = 0;
    for (int i = 0; i < n_tel; i++) valid += tel[i].gps_valid;
    if (!valid) return 1;
    char path[512];
    snprintf(path, sizeof path, "%s.gpx", stem);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<gpx version=\"1.1\" creator=\"Smart Dashcam\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
               " <trk><name>event clip</name><trkseg>\n");
    for (int i = 0; i < n_tel; i++) {
        if (!tel[i].gps_valid) continue;
        struct tm tm;
        gmtime_r(&tel[i].real, &tm);
        char ts[32];
        strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tm);
        fprintf(f, "  <trkpt lat=\"%.6f\" lon=\"%.6f\"><time>%s</time><speed>%.2f</speed></trkpt>\n", tel[i].lat,
                tel[i].lon, ts, tel[i].speed_kmh / 3.6);
    }
    fprintf(f, " </trkseg></trk>\n</gpx>\n");
    fclose(f);
    return 0;
}
