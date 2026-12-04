/* Exercise the actual bundled SRTP library through AppRun. */
#include <srtp2/srtp.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    srtp_err_status_t status = srtp_init();
    if (status != srtp_err_status_ok) {
        fprintf(stderr, "Bundled srtp_init failed: %d\n", (int)status);
        return EXIT_FAILURE;
    }
    const srtp_profile_t profiles[] = {
        srtp_profile_aes128_cm_sha1_80,
        srtp_profile_aes128_cm_sha1_32,
        srtp_profile_aead_aes_128_gcm,
        srtp_profile_aead_aes_256_gcm
    };
    unsigned char key[44] = {0};
    for (size_t i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i) {
        srtp_policy_t policy = {0};
        status = srtp_crypto_policy_set_from_profile_for_rtp(&policy.rtp, profiles[i]);
        if (status == srtp_err_status_ok)
            status = srtp_crypto_policy_set_from_profile_for_rtcp(&policy.rtcp, profiles[i]);
        policy.key = key;
        policy.ssrc.type = ssrc_any_outbound;
        policy.window_size = 128;
        srtp_t session = NULL;
        if (status == srtp_err_status_ok)
            status = srtp_create(&session, &policy);
        if (status != srtp_err_status_ok) {
            fprintf(stderr, "Bundled SRTP profile %d failed: %d\n", (int)profiles[i], (int)status);
            return EXIT_FAILURE;
        }
        srtp_dealloc(session);
    }
    srtp_shutdown();
    puts("Bundled SRTP: all four profiles initialized");
    return EXIT_SUCCESS;
}
