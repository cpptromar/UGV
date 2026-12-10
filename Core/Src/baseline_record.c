#include "baseline_manager.h"
#include "baseline_config.h"
#include "phoenix_config.h"
#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4U && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
               "Baseline record requires binary32 floats");
#define RECORD_MAGIC UINT32_C(0x5048424C)
#define ALL_CHANNELS ((UINT32_C(1) << CH_COUNT) - 1U)

static void put_u32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0U; i < 4U; ++i) { p[i] = (uint8_t)(value >> (8U * i)); }
}
static uint32_t get_u32(const uint8_t *p)
{
    uint32_t value = 0U;
    for (unsigned i = 0U; i < 4U; ++i) { value |= (uint32_t)p[i] << (8U * i); }
    return value;
}
static void put_float(uint8_t *p, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    put_u32(p, bits);
}
static float get_float(const uint8_t *p)
{
    const uint32_t bits = get_u32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}
static uint32_t crc32(const uint8_t *data, size_t n)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0U; i < n; ++i)
    {
        crc ^= data[i];
        for (unsigned j = 0U; j < 8U; ++j)
        { crc = (crc >> 1U) ^ ((crc & 1U) != 0U ? UINT32_C(0xEDB88320) : 0U); }
    }
    return ~crc;
}
static bool valid_reference(const BaselineReference *r)
{
    if ((r->valid_mask & ~ALL_CHANNELS) != 0U ||
        (r->degraded_mask & ~r->valid_mask) != 0U ||
        (r->degraded_mask & ~((UINT32_C(1)<<CH_VOC_RAW) | (UINT32_C(1)<<CH_NOX_RAW))) != 0U ||
        (r->valid_mask & BASELINE_REQUIRED_MASK) != BASELINE_REQUIRED_MASK ||
        (r->valid_mask & BASELINE_TEMP_MASK) == 0U) { return false; }
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if ((r->valid_mask & (UINT32_C(1)<<i)) == 0U) { continue; }
        const bool slow = i == CH_CO2_PPM || i == CH_SCD_TEMP_C || i == CH_SCD_RH_PCT;
        const float x = r->center[i];
        const bool temp = i == CH_SHT_TEMP_C || i == CH_SCD_TEMP_C;
        const bool rh = i == CH_SHT_RH_PCT || i == CH_SCD_RH_PCT;
        const bool gas_raw = i == CH_VOC_RAW || i == CH_NOX_RAW;
        const float low = temp ? -45.0f : 0.0f;
        const float high = temp ? 130.0f : rh ? 100.0f : gas_raw ? 65535.0f : 1000000.0f;
        if (!isfinite(x) || x < low || x > high || !isfinite(r->sigma[i]) ||
            r->sigma[i] < baseline_channel_config[i].noise_floor ||
            r->sigma[i] > fmaxf(baseline_channel_config[i].noise_floor,
                               1.4826f * baseline_channel_config[i].max_clean_span) ||
            r->count[i] < (slow ? BASELINE_MIN_SLOW_COUNT : BASELINE_MIN_FAST_COUNT) ||
            r->count[i] > BASELINE_POINTS) { return false; }
    }
    return true;
}
static bool compatible(const BaselineReference *a, const BaselineReference *b)
{
    if (!valid_reference(a) || !valid_reference(b) || (b->valid_mask & ~a->valid_mask) != 0U)
    { return false; }
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        if ((b->valid_mask & (UINT32_C(1)<<i)) != 0U &&
            fabsf(a->center[i] - b->center[i]) > baseline_channel_config[i].max_reference_shift)
        { return false; }
    }
    return true;
}
static size_t write_reference(uint8_t *p, const BaselineReference *r)
{
    put_u32(p, r->valid_mask);
    put_u32(p + 4U, r->degraded_mask);
    size_t offset = 8U;
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        const bool valid = (r->valid_mask & (UINT32_C(1)<<i)) != 0U;
        put_float(p + offset, valid ? r->center[i] : 0.0f);
        put_float(p + offset + 4U, valid ? r->sigma[i] : 0.0f);
        put_u32(p + offset + 8U, valid ? r->count[i] : 0U);
        offset += 12U;
    }
    return offset;
}
static size_t read_reference(const uint8_t *p, BaselineReference *r)
{
    r->valid_mask = get_u32(p);
    r->degraded_mask = get_u32(p + 4U);
    size_t offset = 8U;
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        r->center[i] = get_float(p + offset);
        r->sigma[i] = get_float(p + offset + 4U);
        r->count[i] = get_u32(p + offset + 8U);
        offset += 12U;
    }
    return offset;
}
bool baseline_encode(const BaselineManager *m, uint8_t *record, size_t size)
{
    if (m == NULL || record == NULL || size != BASELINE_RECORD_BYTES || m->identity == 0U ||
        !compatible(&m->commissioning, &m->stored)) { return false; }
    put_u32(record, RECORD_MAGIC);
    put_u32(record + 4U, BASELINE_RECORD_VERSION);
    put_u32(record + 8U, BASELINE_CONFIG_VERSION);
    put_u32(record + 12U, m->identity);
    put_u32(record + 16U, m->sequence);
    put_u32(record + 20U, BASELINE_RECORD_BYTES);
    put_u32(record + 24U, 0U); /* reserved for future format */
    size_t offset = 28U;
    offset += write_reference(record + offset, &m->commissioning);
    offset += write_reference(record + offset, &m->stored);
    put_u32(record + offset, crc32(record, offset));
    return true;
}
bool baseline_restore(BaselineManager *m, const uint8_t *record, size_t size,
                      uint32_t expected_identity)
{
    if (m == NULL || record == NULL || size != BASELINE_RECORD_BYTES || expected_identity == 0U ||
        get_u32(record) != RECORD_MAGIC || get_u32(record + 4U) != BASELINE_RECORD_VERSION ||
        get_u32(record + 8U) != BASELINE_CONFIG_VERSION || get_u32(record + 12U) != expected_identity ||
        get_u32(record + 20U) != BASELINE_RECORD_BYTES || get_u32(record + 24U) != 0U ||
        crc32(record, size - 4U) != get_u32(record + size - 4U)) { return false; }
    BaselineReference commissioning = {0}, stored = {0};
    size_t offset = 28U;
    offset += read_reference(record + offset, &commissioning);
    (void)read_reference(record + offset, &stored);
    if (!compatible(&commissioning, &stored)) { return false; }
    baseline_init(m, expected_identity);
    m->commissioning = commissioning;
    m->stored = stored;
    m->adaptive = stored;
    m->sequence = get_u32(record + 16U);
    /* Restored values are comparison references, not proof of clean air now. */
    return true;
}
