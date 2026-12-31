// SPDX-License-Identifier: GPL-2.0-or-later
#include <pulse/pulseaudio.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
static int record;
static long long now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}
static void state(pa_context *c, const pa_sink_info *s, int end, void *data) {
    static int last = -1;
    if (s && !strcmp(s->name, "bench") && last != s->state) {
        last = s->state;
        printf("%lld %s\n", now(), last==PA_SINK_RUNNING?"RUNNING":last==PA_SINK_IDLE?"IDLE":"SUSPENDED");
    }
}
static void event(pa_context *c, pa_subscription_event_type_t kind, uint32_t idx, void *d) {
    if ((kind & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_SINK)
        pa_operation_unref(pa_context_get_sink_info_by_index(c, idx, state, NULL));
}
static void audio(pa_stream *s, size_t n, void *d) {
    const void *buf;
    long long t = now();
    if (pa_stream_peek(s, &buf, &n)<0) exit(2);
    if (buf) {
        static FILE *file;
        if (!file) file = fopen("capture.raw","wb");
        long pos = ftell(file);
        fwrite(buf,1,n,file);
        fflush(file);
        printf("%lld PCM %ld %zu\n", t, pos, n);
    }
    if (n) pa_stream_drop(s);
}
static void setup(pa_context *c, void *d) {
    if (pa_context_get_state(c)==PA_CONTEXT_FAILED) exit(3);
    if (pa_context_get_state(c)!=PA_CONTEXT_READY) return;
    pa_context_set_subscribe_callback(c,event,NULL);
    pa_operation_unref(pa_context_subscribe(c,PA_SUBSCRIPTION_MASK_SINK,NULL,NULL));
    pa_operation_unref(pa_context_get_sink_info_by_name(c,"bench",state,NULL));
    if (!record) return;
    pa_sample_spec spec={PA_SAMPLE_S16LE,44100,1};
    pa_stream *s=pa_stream_new(c,"monitor",&spec,NULL);
    pa_stream_set_read_callback(s,audio,NULL);
    pa_buffer_attr a={-1,-1,-1,-1,176};
    if (pa_stream_connect_record(s,"bench.monitor",&a,PA_STREAM_ADJUST_LATENCY|PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND)<0) exit(4);
}
int main(int argc,char **argv) {
    record=argc>1;
    setbuf(stdout,NULL);
    pa_mainloop *m=pa_mainloop_new();
    pa_context *c=pa_context_new(pa_mainloop_get_api(m),"observe");
    pa_context_set_state_callback(c,setup,NULL);
    if(pa_context_connect(c,NULL,0,NULL)<0) return 5;
    return pa_mainloop_run(m,NULL);
}
