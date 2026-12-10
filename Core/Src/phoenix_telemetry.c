#include "phoenix_telemetry.h"
#include <stdio.h>
#include <math.h>
#include <inttypes.h>
static uint16_t crc16(const char *s, size_t n)
{
    uint16_t crc=0xffffU;
    while(n--) {
        crc ^= (uint16_t)(uint8_t)*s++ << 8;
        for(unsigned i=0;i<8;i++) crc=(uint16_t)((crc<<1)^((crc&0x8000U)?0x1021U:0U));
    }
    return crc;
}
static unsigned points(float score)
{
    if(!isfinite(score)||score<0.0f) return 0U;
    if(score>100.0f) score=100.0f;
    return (unsigned)(score*100.0f+0.5f);
}
size_t phoenix_telemetry_encode(char *dst, size_t cap, uint32_t seq,
    const PhoenixTraceFrame *f, bool bench)
{
    if(!dst || !f || cap<8U || (unsigned)f->output>7U || (unsigned)f->state>6U) return 0;
    unsigned status=(f->frame_ok?1U:0U)|(f->tie?2U:0U)|(f->no_data?4U:0U)|
        (f->no_fire_assessable?8U:0U)|(f->ratio_available?16U:0U);
    int n=snprintf(dst,cap,"PHX1,%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%u,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%u,%u,%u",
        seq,f->frame_ms,bench?1U:0U,(unsigned)f->output,(unsigned)f->state,status,
        f->reasons,f->families,f->assessable_mask,points(f->no_fire_score),points(f->score[0]),
        points(f->score[1]),points(f->score[2]),points(f->score[3]),points(f->score[4]));
    if(n<0 || (size_t)n>=cap || cap-(size_t)n<7U) return 0;
    int tail=snprintf(dst+n,cap-(size_t)n,"*%04X\n",(unsigned)crc16(dst,(size_t)n));
    return tail==6 ? (size_t)n+6U : 0U;
}

/* Values encoded in milli-units, without float printf. INT32_MIN = nonfinite. */
static int32_t milli(float v)
{
    if (!isfinite(v) || fabsf(v) > 2000000.0f) return INT32_MIN;
    return (int32_t)roundf(v * 1000.0f);
}
size_t phoenix_raw_log_encode(char *dst, size_t cap, uint32_t seq,
    const PhoenixTraceFrame *f)
{
    if (!dst || !f || !cap) return 0;
    int n = snprintf(dst, cap, "RAW1,%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%u,%u,%u",
        seq, f->frame_ms, (unsigned)f->output, (unsigned)f->state,
        (unsigned)f->frame_ok, f->reasons, f->families,
        points(f->no_fire_score), points(f->score[0]), points(f->score[1]),
        points(f->score[2]), points(f->score[3]), points(f->score[4]));
    if (n < 0 || (size_t)n >= cap) return 0;
    size_t used = (size_t)n;
    for (unsigned i=0; i<CH_COUNT+2U; ++i) {
        const SensorSample *v = i<CH_COUNT ? &f->raw.channel[i] : &f->gas_index[i-CH_COUNT];
        n = snprintf(dst+used, cap-used, ",%" PRId32 ",%u,%" PRIu32 ",%" PRIu32,
            milli(v->value), (unsigned)v->quality, v->sample_ms, v->epoch);
        if (n<0 || (size_t)n>=cap-used) return 0;
        used += (size_t)n;
    }
    if (cap-used<7U) return 0;
    n = snprintf(dst+used, cap-used, "*%04X\n", (unsigned)crc16(dst,used));
    return n==6 ? used+6U : 0U;
}
