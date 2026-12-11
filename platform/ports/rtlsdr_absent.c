/*
 * Host-only stand-in for librtlsdr, linked into the reference (Linux) build of dump1090 that
 * platform/wt uses to check the guest's decode of modes1.bin. With --ifile dump1090 reads IQ
 * samples from the file and touches the radio only in rtlsdr_close() at exit (with a NULL
 * device), so every entry point here reports "no device". The QNX build links the real
 * librtlsdr from the QNX apk repository.
 */
#include <stdint.h>
#include <stddef.h>

#include <rtl-sdr.h>

uint32_t rtlsdr_get_device_count(void) { return 0; }

int rtlsdr_get_device_usb_strings(uint32_t index, char *manufact, char *product, char *serial)
{
    (void)index; (void)manufact; (void)product; (void)serial;
    return -1;
}

int rtlsdr_open(rtlsdr_dev_t **dev, uint32_t index) { (void)index; *dev = NULL; return -1; }
int rtlsdr_close(rtlsdr_dev_t *dev) { (void)dev; return 0; }
int rtlsdr_get_tuner_gain(rtlsdr_dev_t *dev) { (void)dev; return 0; }
int rtlsdr_get_tuner_gains(rtlsdr_dev_t *dev, int *gains) { (void)dev; (void)gains; return 0; }
int rtlsdr_set_tuner_gain(rtlsdr_dev_t *dev, int gain) { (void)dev; (void)gain; return -1; }
int rtlsdr_set_tuner_gain_mode(rtlsdr_dev_t *dev, int manual) { (void)dev; (void)manual; return -1; }
int rtlsdr_set_agc_mode(rtlsdr_dev_t *dev, int on) { (void)dev; (void)on; return -1; }
int rtlsdr_set_freq_correction(rtlsdr_dev_t *dev, int ppm) { (void)dev; (void)ppm; return -1; }
int rtlsdr_set_center_freq(rtlsdr_dev_t *dev, uint32_t freq) { (void)dev; (void)freq; return -1; }
int rtlsdr_set_sample_rate(rtlsdr_dev_t *dev, uint32_t rate) { (void)dev; (void)rate; return -1; }
int rtlsdr_reset_buffer(rtlsdr_dev_t *dev) { (void)dev; return -1; }

int rtlsdr_read_async(rtlsdr_dev_t *dev, rtlsdr_read_async_cb_t cb, void *ctx,
                      uint32_t buf_num, uint32_t buf_len)
{
    (void)dev; (void)cb; (void)ctx; (void)buf_num; (void)buf_len;
    return -1;
}
