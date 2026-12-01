/* sample_hdmi_av_sync.c - HDMI audio/video sync playback (AV sync + loop stress test, A2/X2 generic)
 *
 * Increments over the older vo/drm sample_hdmi_play.c / sample_hdmi_av.c:
 *   - AV sync clock = actual audio playback position hw_pos = appl_ptr - DELAY
 *     (the old version used appl_ptr; with a full ALSA buffer video ran a
 *     constant ~85ms ahead of the audio)
 *   - software volume -V (HDMI sound card has no hw volume control, >100 = gain)
 *   - loop stress test -L (0 = infinite; audio rewinds with fseek so the clock
 *     keeps running, both streams wrap on the same clock, no drift at the
 *     loop boundary)
 *   - display mode: by default matched from EDID by source size (-w -h) with
 *     the highest refresh rate, -m WxH[@R] overrides (1080p not hardcoded)
 *   - -a none video-only mode (system clock drives video, for boards without
 *     an HDMI sound card)
 *
 * Plays materials pre-generated with ffmpeg on the PC (how-to lives in netdisk
 * file/hdmi/test_media/av_play/):
 *   video = raw NV12 frame sequence <prefix>_0001.nv12 (numbering starts at 1)
 *   audio = S32LE/48k/2ch raw PCM
 *
 * Quick build on board: gcc -O2 -I/usr/include/libdrm sample_hdmi_av_sync.c -o sample_hdmi_av_sync -ldrm -lm -lpthread
 * Before running (X2: the two HDMI audio ko modules are not auto-loaded; skip
 * this on boards that already have the sound card up):
 *           sudo insmod /mnt/system/ko/soph_dw_hdmi_i2s.ko
 *           sudo insmod /mnt/system/ko/soph_hdmi_card.ko
 *           sudo systemctl stop SophonHDMI.service   (SophUI grabs drm master)
 * Run:      sudo ./sample_hdmi_av_sync -v <frame_prefix> -a <pcm|none> [-f frames] [-c card]
 *           [-w width] [-h height] [-r fps] [-m WxH[@refresh]] [-V volume] [-L loops] [-d seconds]
 *           e.g.:  sudo ./sample_hdmi_av_sync -v /data/media_lol/frame -a /data/media_lol/audio.raw \
 *                          -f 3602 -w 1920 -h 1080 -r 30 -V 200 -L 0
 * After:    sudo systemctl start SophonHDMI.service
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <poll.h>
#include <inttypes.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <sound/asound.h>

/* ---------------- common state ---------------- */
static volatile sig_atomic_t g_run = 1;
static void onint(int s) { g_run = 0; (void)s; }

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ---------------- material parameters ---------------- */
static const char *g_vprefix = "/data/media/frame";  /* frame file prefix */
static const char *g_apath   = "/data/media/audio.raw";
static const char *g_mode_arg = NULL;          /* -m WxH[@R] display mode override, NULL = auto */
static unsigned g_rate = 48000, g_ch = 2;
static int g_volume = 100;                   /* software volume 0-N, 100 = unity, >100 = gain */
static unsigned g_vw = 1920, g_vh = 1080, g_fps = 30;
static unsigned g_frames = 600;            /* total video frames */
static int g_loops = 1;                     /* play count, 0 = infinite */
static int64_t g_total_frames;              /* total audio frames (loop anchor) */
static volatile int g_loop_cnt = 0;         /* completed loops */
static volatile int g_xruns = 0;            /* audio underrun counter */
static volatile double g_vclock0 = 0;       /* video-only mode: monotonic clock at start */

/* AV sync: actual audio playback position = master clock
 * (audio thread maintains delay, video thread reads it) */
static volatile int64_t g_audio_pos = 0;   /* frames written to the card (appl_ptr) */
static volatile int64_t g_audio_delay = 0; /* buffered frames not yet played (appl-hw) */
static volatile sig_atomic_t g_av_start = 0; /* first audio write done, video may start */
static volatile sig_atomic_t g_audio_done = 0; /* audio thread finished (EOF or error) */

/* ---------------- video thread (DRM) ---------------- */
struct av_drm_ctx {
    int fd;
    drmModeRes *res;
    drmModeConnector *conn;
    uint32_t conn_id, crtc_id;
    uint32_t fb_id[2];
    uint8_t *pix[2];           /* mmap'ed NV12 pointers (Y at 0, UV at pitch*h) */
    uint32_t width, height, pitch;
    int current;
};

static int drm_setup(struct av_drm_ctx *d)
{
    d->fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (d->fd < 0) { perror("open card0"); return -1; }
    if (drmSetMaster(d->fd)) { perror("drmSetMaster (run: systemctl stop SophonHDMI.service first)"); return -1; }

    d->res = drmModeGetResources(d->fd);
    if (!d->res) { perror("GetResources"); return -1; }

    /* clean up: release CMA held by stale fbs from a previous run */
    for (int i = 0; i < d->res->count_crtcs; i++) {
        drmModeCrtc *c = drmModeGetCrtc(d->fd, d->res->crtcs[i]);
        if (c && c->mode_valid) {
            drmModeSetCrtc(d->fd, c->crtc_id, 0, 0, 0, NULL, 0, NULL);
            printf("[video] disabled stale crtc %u\n", c->crtc_id);
        }
        if (c) drmModeFreeCrtc(c);
    }

    d->conn = NULL;
    for (int i = 0; i < d->res->count_connectors; i++) {
        drmModeConnector *c = drmModeGetConnector(d->fd, d->res->connectors[i]);
        if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
            d->conn = c;
            d->conn_id = c->connector_id;
            break;
        }
        if (c) drmModeFreeConnector(c);
    }
    if (!d->conn) { fprintf(stderr, "no connected connector\n"); return -1; }

    /* display mode: by default match EDID by source size (-w -h) and pick the
       highest refresh rate; -m WxH[@R] overrides explicitly (without @R the
       highest refresh at that size is picked too, 59.94/60 treated as same) */
    drmModeModeInfo *mode = NULL;
    unsigned mw = g_vw, mh = g_vh, mr = 0;
    if (g_mode_arg) {
        if (sscanf(g_mode_arg, "%ux%u@%u", &mw, &mh, &mr) < 2) {
            fprintf(stderr, "-m format: WxH[@R], e.g. 1920x1080 or 1920x1080@60\n");
            return -1;
        }
    }
    for (int i = 0; i < d->conn->count_modes; i++) {
        drmModeModeInfo *m = &d->conn->modes[i];
        if (m->hdisplay != mw || m->vdisplay != mh)
            continue;
        if (mr && m->vrefresh != mr && m->vrefresh != mr + 1)
            continue;
        if (!mode || m->vrefresh > mode->vrefresh)
            mode = m;
    }
    if (!mode) {
        fprintf(stderr, "[video] no %ux%u%s mode in EDID, available:\n", mw, mh,
                mr ? "@" : "");
        for (int i = 0; i < d->conn->count_modes && i < 16; i++)
            fprintf(stderr, "  %ux%u@%u\n", d->conn->modes[i].hdisplay,
                    d->conn->modes[i].vdisplay, d->conn->modes[i].vrefresh);
        return -1;
    }
    if (!mode) { fprintf(stderr, "no mode\n"); return -1; }
    d->width = mode->hdisplay;
    d->height = mode->vdisplay;
    if (d->width != g_vw || d->height != g_vh) {
        fprintf(stderr, "[video] material %ux%u != display mode %ux%u, regenerate material\n",
                g_vw, g_vh, d->width, d->height);
        return -1;
    }
    printf("[video] mode %ux%u@%u \"%s\"\n", d->width, d->height,
           mode->vrefresh, mode->name);

    d->crtc_id = 0;
    if (d->conn->encoder_id) {
        drmModeEncoder *e = drmModeGetEncoder(d->fd, d->conn->encoder_id);
        if (e) {
            if (e->crtc_id)
                d->crtc_id = e->crtc_id;
            if (!d->crtc_id) {
                for (int i = 0; i < d->res->count_crtcs; i++)
                    if (e->possible_crtcs & (1 << i)) {
                        d->crtc_id = d->res->crtcs[i];
                        break;
                    }
            }
            drmModeFreeEncoder(e);
        }
    }
    if (!d->crtc_id && d->res->count_crtcs > 0)
        d->crtc_id = d->res->crtcs[0];
    if (!d->crtc_id) { fprintf(stderr, "no crtc\n"); return -1; }

    /* double dumb buffer, NV12: dumb created at 8bpp as (w, h*3/2), AddFB 2 planes */
    for (int i = 0; i < 2; i++) {
        struct drm_mode_create_dumb creq = {
            .width = d->width, .height = d->height * 3 / 2, .bpp = 8 };
        if (drmIoctl(d->fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq)) {
            perror("CREATE_DUMB"); return -1;
        }
        unsigned handles[4] = { creq.handle, creq.handle };
        unsigned pitches[4]  = { creq.pitch, creq.pitch };
        unsigned offsets[4]  = { 0, creq.pitch * d->height };
        if (drmModeAddFB2(d->fd, d->width, d->height, DRM_FORMAT_NV12,
                          handles, pitches, offsets, &d->fb_id[i], 0)) {
            perror("AddFB2"); return -1;
        }
        struct drm_mode_map_dumb mreq = { .handle = creq.handle };
        if (drmIoctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq)) {
            perror("MAP_DUMB"); return -1;
        }
        d->pitch = creq.pitch;
        d->pix[i] = mmap(NULL, creq.size, PROT_READ | PROT_WRITE,
                         MAP_SHARED, d->fd, mreq.offset);
        if (d->pix[i] == MAP_FAILED) { perror("mmap"); return -1; }
    }

    if (drmModeSetCrtc(d->fd, d->crtc_id, d->fb_id[0], 0, 0,
                       &d->conn_id, 1, mode)) {
        perror("SetCrtc"); return -1;
    }
    d->current = 0;
    return 0;
}

static void *video_thread(void *arg)
{
    struct av_drm_ctx *d = arg;
    char path[512];

    /* video start time = moment audio starts writing (audio thread sets this after PREPARE) */
    while (g_run && !g_av_start)
        usleep(1000);

    int64_t last_frame = -1;
    double tv_last = -1;                      /* video-only mode: detect wrap to count loops */
    uint8_t *y_plane, *uv_plane;
    size_t ysz = (size_t)d->pitch * d->height;
    uint8_t *src = malloc(ysz);            /* fread buffer */
    if (!src) return NULL;

    while (g_run) {
        /* master clock decides which frame to show.
           audio mode: hw_pos = written - not-yet-played, removes the constant
           lead the ALSA buffer would otherwise introduce
           video-only (-a none): CLOCK_MONOTONIC system clock
           loop mode: modulo by material duration (seconds), both streams anchor
           to the same clock, no drift accumulates at loop boundaries */
        double t_sec;
        if (g_apath) {
            t_sec = (double)(g_audio_pos - g_audio_delay) / g_rate;
            /* period = audio file duration, same clock the audio thread's fseek
               rewind anchors to, so no accumulated drift */
            if (g_loops != 1 && g_total_frames > 0)
                t_sec = fmod(t_sec, (double)g_total_frames / g_rate);
        } else {
            t_sec = now_sec() - g_vclock0;
            if (g_loops != 1 && g_frames > 0)
                t_sec = fmod(t_sec, (double)g_frames / g_fps);
            if (tv_last > 0 && t_sec < tv_last) {
                /* wrap after modulo (loop tail -> loop head) means one loop done */
                g_loop_cnt++;
                printf("[loop] #%d done, xruns=%d\n", g_loop_cnt, g_xruns);
                if (g_loops > 0 && g_loop_cnt >= g_loops) break;
            }
            tv_last = t_sec;
        }
        int64_t want = (int64_t)(t_sec * g_fps);
        if (want >= (int64_t)g_frames) {
            if (g_loops != 1) { usleep(2000); continue; }  /* tail gap, wait for next loop */
            break;                                          /* material finished */
        }
        if (g_apath && g_audio_done) break;                 /* audio over, stop waiting on the clock */
        if (want < 0) want = 0;
        if (want == last_frame) { usleep(2000); continue; }  /* same frame, wait */

        snprintf(path, sizeof(path), "%s_%04" PRId64 ".nv12", g_vprefix, want + 1);
        FILE *f = fopen(path, "rb");
        if (!f) { fprintf(stderr, "open %s: %s\n", path, strerror(errno)); break; }

        uint8_t *dst = d->pix[d->current ^ 1];
        y_plane = dst;
        uv_plane = dst + (size_t)d->pitch * d->height;
        /* Y plane */
        if (fread(src, 1, (size_t)g_vw * g_vh, f) != (size_t)g_vw * g_vh) {
            fprintf(stderr, "read Y fail %s\n", path); fclose(f); break;
        }
        for (unsigned r = 0; r < g_vh; r++)
            memcpy(y_plane + (size_t)r * d->pitch, src + (size_t)r * g_vw, g_vw);
        /* UV plane (interleaved, height h/2) */
        if (fread(src, 1, (size_t)g_vw * g_vh / 2, f) != (size_t)g_vw * g_vh / 2) {
            fprintf(stderr, "read UV fail %s\n", path); fclose(f); break;
        }
        fclose(f);
        for (unsigned r = 0; r < g_vh / 2; r++)
            memcpy(uv_plane + (size_t)r * d->pitch, src + (size_t)r * g_vw, g_vw);

        int next = d->current ^ 1;
        if (drmModePageFlip(d->fd, d->crtc_id, d->fb_id[next],
                            DRM_MODE_PAGE_FLIP_EVENT, NULL) == 0) {
            drmEventContext ev = { .version = 2 };
            struct pollfd pfd = { .fd = d->fd, .events = POLLIN };
            poll(&pfd, 1, 100);
            drmHandleEvent(d->fd, &ev);
            d->current = next;
        } else {
            drmModeSetCrtc(d->fd, d->crtc_id, d->fb_id[next], 0, 0,
                           &d->conn_id, 1, &d->conn->modes[0]);
            d->current = next;
        }
        last_frame = want;
    }
    free(src);
    return NULL;
}

/* ---------------- audio thread (bare ALSA ioctl) ---------------- */
struct audio_ctx {
    int fd;
    unsigned rate, ch;
    snd_pcm_uframes_t period;
    int64_t frame_pos;
    FILE *fp;
};

#define IV_SAMPLE_BITS 0
#define IV_FRAME_BITS  1
#define IV_RATE        3
#define IV_CHANNELS    2
#define IV_PERIOD_SIZE 5
#define IV_PERIODS     7
#define IV_BUFFER_SIZE 9

static void ivl_open(struct snd_pcm_hw_params *p)
{
    for (int i = 0; i < SNDRV_PCM_HW_PARAM_LAST_INTERVAL -
                    SNDRV_PCM_HW_PARAM_FIRST_INTERVAL + 1; i++) {
        p->intervals[i].min = 0;
        p->intervals[i].max = ~0U;
        p->intervals[i].openmin = p->intervals[i].openmax = 1;
    }
}

static void ivl_set(struct snd_pcm_hw_params *p, int idx, unsigned v)
{
    p->intervals[idx].min = p->intervals[idx].max = v;
    p->intervals[idx].integer = 1;
    p->intervals[idx].openmin = p->intervals[idx].openmax = 0;
    p->intervals[idx].empty = 0;
}

static int audio_open(struct audio_ctx *a, int card)
{
    char path[64];
    snprintf(path, sizeof(path), "/dev/snd/pcmC%dD0p", card);
    a->fd = open(path, O_RDWR);
    if (a->fd < 0) { perror(path); return -1; }

    a->rate = g_rate; a->ch = g_ch;
    snd_pcm_uframes_t period = 1024;

    struct snd_pcm_hw_params pw;
    memset(&pw, 0, sizeof(pw));
    ivl_open(&pw);
    pw.masks[0].bits[0] = 1U << 3;   /* ACCESS RW_INTERLEAVED */
    pw.masks[1].bits[0] = 1U << 10;  /* FORMAT S32_LE */
    pw.masks[2].bits[0] = 1U;        /* SUBFORMAT STD */
    ivl_set(&pw, IV_SAMPLE_BITS, 32);
    ivl_set(&pw, IV_FRAME_BITS, 32 * a->ch);
    ivl_set(&pw, IV_RATE, a->rate);
    ivl_set(&pw, IV_CHANNELS, a->ch);
    ivl_set(&pw, IV_PERIOD_SIZE, period);
    ivl_set(&pw, IV_PERIODS, 4);
    ivl_set(&pw, IV_BUFFER_SIZE, period * 4);
    a->period = period;

    if (ioctl(a->fd, SNDRV_PCM_IOCTL_HW_PARAMS, &pw) < 0) {
        perror("audio HW_PARAMS"); return -1;
    }

    struct snd_pcm_sw_params sw;
    memset(&sw, 0, sizeof(sw));
    sw.period_step = 1;
    sw.avail_min = period;
    sw.start_threshold = period * 2;
    sw.stop_threshold = period * 4;
    if (ioctl(a->fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0) {
        perror("audio SW_PARAMS"); return -1;
    }
    a->frame_pos = 0;
    printf("[audio] %s open: %uHz %uch S32_LE period=%lu\n",
           path, a->rate, a->ch, (unsigned long)a->period);
    return 0;
}

static void *audio_thread(void *arg)
{
    struct audio_ctx *a = arg;
    uint32_t *buf = malloc(a->period * a->ch * sizeof(uint32_t));
    struct snd_xferi xf;
    int errs = 0, started = 0;
    size_t frame_bytes = a->ch * sizeof(uint32_t);

    while (g_run) {
        size_t n = fread(buf, frame_bytes, a->period, a->fp);
        if (n == 0) {
            /* PCM done: in loop mode rewind and keep writing (clock keeps
               running), in single-play mode exit */
            if (g_loops != 1) {
                g_loop_cnt++;
                printf("[loop] #%d done, xruns=%d\n", g_loop_cnt, g_xruns);
                if (g_loops > 0 && g_loop_cnt >= g_loops) break;
                fseek(a->fp, 0, SEEK_SET);
                continue;
            }
            break;
        }
        if (g_volume != 100) {
            int32_t *smp = (int32_t *)buf;
            size_t total = n * a->ch;
            for (size_t k = 0; k < total; k++) {
                int64_t v = (int64_t)smp[k] * g_volume / 100;
                smp[k] = (int32_t)v;
            }
        }
        xf.buf = buf;
        xf.frames = n;
        xf.result = 0;
        if (ioctl(a->fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xf) < 0) {
            if (errno == EPIPE) {
                g_xruns++;
                ioctl(a->fd, SNDRV_PCM_IOCTL_PREPARE);
                if (++errs > 50) break;
                continue;
            }
            if (errno == EBADFD) {
                if (ioctl(a->fd, SNDRV_PCM_IOCTL_PREPARE) == 0) {
                    if (!started) { started = 1; g_av_start = 1; }
                    continue;
                }
                perror("PREPARE"); break;
            }
            perror("WRITEI"); break;
        }
        /* advance the master clock only after a successful write;
           DELAY = buffered frames not yet played, video converts it to the
           real playback position */
        a->frame_pos += n;
        g_audio_pos = a->frame_pos;
        snd_pcm_sframes_t del;
        if (ioctl(a->fd, SNDRV_PCM_IOCTL_DELAY, &del) == 0 && del >= 0)
            g_audio_delay = del;
        if (!started) { started = 1; g_av_start = 1; }
    }
    g_audio_done = 1;
    ioctl(a->fd, SNDRV_PCM_IOCTL_DRAIN);
    free(buf);
    return NULL;
}

/* ---------------- main ---------------- */
int main(int argc, char **argv)
{
    int duration = 0, card = -1;
    int opt;
    while ((opt = getopt(argc, argv, "v:a:f:c:w:h:r:m:d:V:L:")) != -1) {
        switch (opt) {
        case 'v': g_vprefix = optarg; break;
        case 'a': g_apath = optarg; break;
        case 'f': g_frames = atoi(optarg); break;
        case 'c': card = atoi(optarg); break;
        case 'w': g_vw = atoi(optarg); break;
        case 'h': g_vh = atoi(optarg); break;
        case 'r': g_fps = atoi(optarg); break;
        case 'm': g_mode_arg = optarg; break;
        case 'd': duration = atoi(optarg); break;
        case 'V': g_volume = atoi(optarg); break;
        case 'L': g_loops = atoi(optarg); break;
        default:
            fprintf(stderr,
                "usage: %s -v <frame_prefix> -a <pcm|none> [-f frames] [-c card]\n"
                "       [-w width] [-h height] [-r fps] [-m WxH[@refresh]] [-d seconds]\n"
                "       [-V volume(0-N,>100=gain)] [-L loops(0=infinite)]\n"
                "frame files are named <prefix>_0001.nv12 (numbering starts at 1)\n"
                "-a none = video-only mode (system clock driven, no sound card needed)\n",
                argv[0]);
            return 1;
        }
    }

    signal(SIGINT, onint);
    setvbuf(stdout, NULL, _IONBF, 0);
    struct av_drm_ctx drm = {0};
    struct audio_ctx aud = {0};

    /* sound card auto-detect: first card whose id contains "hdmi" */
    if (card < 0) {
        card = 2;
        for (int c = 0; c < 8; c++) {
            char p[64], nm[128];
            snprintf(p, sizeof(p), "/proc/asound/card%d/id", c);
            FILE *fp = fopen(p, "r");
            if (!fp) continue;
            if (fgets(nm, sizeof(nm), fp) && strstr(nm, "hdmi")) card = c;
            fclose(fp);
        }
    }

    /* -a none = video-only mode: no sound card, system clock driven */
    int audio_on = 1;
    if (g_apath && strcmp(g_apath, "none") == 0) {
        g_apath = NULL;
        audio_on = 0;
    }

    if (audio_on) {
        aud.fp = fopen(g_apath, "rb");
        if (!aud.fp) { perror(g_apath); return 1; }

        /* total audio frames = modulo period in loop mode */
        fseek(aud.fp, 0, SEEK_END);
        long asz = ftell(aud.fp);
        fseek(aud.fp, 0, SEEK_SET);
        g_total_frames = asz / (long)(g_ch * 4);
        printf("[loop] audio %.2fs (%ld frames), video %u frames @%ufps, loops=%d\n",
               (double)g_total_frames / g_rate, (long)g_total_frames, g_frames, g_fps, g_loops);
    }

    if (drm_setup(&drm)) { fprintf(stderr, "drm setup failed\n"); return 1; }
    if (audio_on && audio_open(&aud, card)) { fprintf(stderr, "audio open failed\n"); return 1; }

    pthread_t vt, at;
    if (!audio_on) { g_vclock0 = now_sec(); g_av_start = 1; }
    pthread_create(&vt, NULL, video_thread, &drm);
    if (audio_on) pthread_create(&at, NULL, audio_thread, &aud);
    printf("playing %u frames @%ufps loops=%d ... Ctrl-C to stop\n",
           g_frames, g_fps, g_loops);

    if (duration > 0) {
        double t0 = now_sec();
        while (g_run && now_sec() - t0 < duration)
            sleep(1);
        g_run = 0;
    }
    pthread_join(vt, NULL);
    if (audio_on) pthread_join(at, NULL);

    if (audio_on) {
        ioctl(aud.fd, SNDRV_PCM_IOCTL_DRAIN);
        close(aud.fd);
        fclose(aud.fp);
    }
    for (int i = 0; i < 2; i++)
        if (drm.pix[i] && drm.pix[i] != MAP_FAILED)
            munmap(drm.pix[i], drm.pitch * drm.height * 3 / 2);
    drmDropMaster(drm.fd);
    close(drm.fd);
    printf("done: loops=%d xruns=%d\n", g_loop_cnt, g_xruns);
    return 0;
}
