/*
 * dgtz_smoke.c - teste de fumaça da biblioteca: abre a placa com a configuração padrão,
 * lê N eventos do canal 0 + TR0 e imprime um resumo. Uso: dgtz_smoke.exe [N]
 */
#include <stdio.h>
#include <stdlib.h>
#include "dgtz.h"

static void on_log(int level, const char *message, void *user)
{
    (void)user;
    printf("[%s] %s\n", level == DGTZ_LOG_ERROR ? "ERROR" : level == DGTZ_LOG_WARNING ? "WARN" : "INFO", message);
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 10;
    DgtzConfig cfg;
    DgtzInfo info;
    DgtzDevice *dev = NULL;
    DgtzEventMeta *meta = NULL;
    float *samples = NULL;
    int32_t read = 0, e, s, i, floats_per_event;
    DgtzStatus st;

    if (n < 1) n = 1;
    dgtz_set_log_callback(on_log, NULL);

    dgtz_config_default(&cfg);
    cfg.channel_mask = 0x0001;              /* só o canal 0 (mais o TR0 digitalizado) */

    st = dgtz_open(&cfg, &dev);
    if (st != DGTZ_OK) {
        printf("open failed: %s\n  detail: %s\n", dgtz_status_text(st), dgtz_last_error(NULL));
        return 1;
    }
    dgtz_get_info(dev, &info);
    floats_per_event = info.slot_count * info.record_length;

    samples = (float *)malloc((size_t)n * (size_t)floats_per_event * sizeof(float));
    meta = (DgtzEventMeta *)malloc((size_t)n * sizeof(DgtzEventMeta));
    if (samples == NULL || meta == NULL) { printf("out of memory\n"); dgtz_close(dev); return 1; }

    st = dgtz_start(dev);
    if (st == DGTZ_OK)
        st = dgtz_read_events(dev, n, 5000, samples, n * floats_per_event, meta, &read);
    dgtz_stop(dev);

    printf("read status: %s, events: %d of %d\n", dgtz_status_text(st), (int)read, n);
    for (e = 0; e < read; e++) {
        printf("event %u (tag %u):", (unsigned)meta[e].event_counter, (unsigned)meta[e].trigger_time_tag[0]);
        for (s = 0; s < info.slot_count; s++) {
            const float *w = samples + (size_t)e * floats_per_event + (size_t)s * info.record_length;
            float lo = w[0], hi = w[0];
            for (i = 1; i < info.record_length; i++) {
                if (w[i] < lo) lo = w[i];
                if (w[i] > hi) hi = w[i];
            }
            printf("  slot %d: min %.1f max %.1f", (int)info.slot_id[s], lo, hi);
        }
        printf("\n");
    }

    free(samples);
    free(meta);
    dgtz_close(dev);
    return st == DGTZ_OK ? 0 : 1;
}
