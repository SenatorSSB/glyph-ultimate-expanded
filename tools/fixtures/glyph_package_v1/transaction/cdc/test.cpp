#define GLYPH_CDC_COORDINATION_TEST 1
#include "comms/CoordinatedCdcStream.hpp"

extern "C" void TinyUSB_Device_Task() { ++task_calls; }
int main() {
    VectorStream serial;
    CoordinatedCdcStream stream(serial);
    for (unsigned i=0;i<2000;++i) {
        assert(stream.available()==0 && stream.peek()==-1 && stream.read()==-1);
        delay(1);
    }
    assert(read_calls==0 && task_calls>=2000);
    configured=true;
    assert(stream.read()==-1 && !read_calls);
    for (unsigned i=0;i<129;++i) rx.push_back(i);
    __usb_mutex.held=true;
    assert(stream.read()==-1 && !read_calls);
    __usb_mutex.held=false;
    for (int i=0;i<129;++i) {
        assert(stream.available()>0 && stream.peek()==i && stream.read()==i);
    }
    assert(read_calls==3 && !__usb_mutex.held);
    configured=false;
    assert(stream.read()==-1 && read_calls==3);
    configured=true;
    rx.push_back(42);
    assert(stream.read()==42 && read_calls==4 && !__usb_mutex.held);
}
