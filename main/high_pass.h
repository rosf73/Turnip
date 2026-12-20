// The microphone's raw signal slowly wanders by several 100k, far below what
// people can hear. This 60 Hz high-pass, the same as in
// tests/mic_record/record.py, removes that and keeps the voice.
#pragma once

// All zeros to start.
typedef struct {
    float last_in, last_out;
} high_pass_t;

static inline float high_pass(high_pass_t *filter, float in) {
    const float keep = 0.97698f;  // 1 / (1 + 2 * pi * 60 / 16000)
    filter->last_out = keep * (filter->last_out + in - filter->last_in);
    filter->last_in = in;
    return filter->last_out;
}
