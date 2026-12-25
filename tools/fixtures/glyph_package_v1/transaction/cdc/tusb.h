#pragma once
// Only FIFO and endpoint state are mocked. Access to an unconfigured endpoint,
// popping an empty FIFO or bypassing the IRQ lock fails the host test.
#include <pico/mutex.h>
#include <deque>
inline mutex_t __usb_mutex;
inline bool configured=false;
inline unsigned read_calls=0, task_calls=0;
inline std::deque<uint8_t> rx;
inline bool tud_ready() { assert(__usb_mutex.held); return configured; }
inline size_t tud_cdc_n_available(unsigned) { assert(tud_ready()); return rx.size(); }
inline size_t tud_cdc_n_read(unsigned, uint8_t *dst, size_t count) {
    assert(tud_ready() && !rx.empty());
    ++read_calls;
    const auto n=std::min(count,rx.size());
    for (size_t i=0;i<n;++i) { dst[i]=rx.front(); rx.pop_front(); }
    return n;
}
constexpr unsigned CFG_TUD_CDC_TX_BUFSIZE=64;
inline bool tud_cdc_n_connected(unsigned) { return tud_ready(); }
inline size_t tud_cdc_n_write_available(unsigned) { return CFG_TUD_CDC_TX_BUFSIZE; }
inline unsigned tud_cdc_n_write_flush(unsigned) { return 0; }
inline size_t tud_cdc_n_write(unsigned,const uint8_t *,size_t n) { return n; }
