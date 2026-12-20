#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
    struct WdaStream;
    WdaStream* t4c_wda_open(const char* path, int32_t create);
    void t4c_wda_close(WdaStream* stream);
    int32_t t4c_wda_remaining(WdaStream* stream, uint64_t* output);
    int32_t t4c_wda_read(WdaStream* stream, void* data, size_t size, const uint8_t* mask);
    int32_t t4c_wda_write(WdaStream* stream, const void* data, size_t size, const uint8_t* mask);
}
