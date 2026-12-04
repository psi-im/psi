/* Exercise the PipeWire client runtime and the GStreamer device probe.
 * Run through the extracted AppImage's actual AppRun without a server.
 */
#include <gst/gst.h>
#include <pipewire/pipewire.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    pw_init(&argc, &argv);
    struct pw_thread_loop *loop = pw_thread_loop_new("psi-appimage-probe", NULL);
    if (!loop) {
        fputs("Cannot initialize bundled PipeWire thread loop\n", stderr);
        return EXIT_FAILURE;
    }
    struct pw_context *context = pw_context_new(pw_thread_loop_get_loop(loop), NULL, 0);
    if (!context) {
        fputs("Cannot initialize bundled PipeWire context\n", stderr);
        pw_thread_loop_destroy(loop);
        return EXIT_FAILURE;
    }
    pw_context_destroy(context);
    pw_thread_loop_destroy(loop);

    gst_init(&argc, &argv);
    GstDeviceProvider *provider = gst_device_provider_factory_get_by_name("pipewiredeviceprovider");
    if (!provider) {
        fputs("Cannot initialize GStreamer PipeWire device provider\n", stderr);
        return EXIT_FAILURE;
    }
    /* A missing server can yield no devices; it must not crash the process. */
    GList *devices = gst_device_provider_get_devices(provider);
    g_list_free_full(devices, (GDestroyNotify)gst_object_unref);
    gst_object_unref(provider);
    gst_deinit();
    puts("PipeWire context and device probe completed");
    return EXIT_SUCCESS;
}
