#include "sensor_manager.h"
#include "phoenix_config.h"
#include <math.h>
#include <string.h>

/* Minimum preparation intervals before measurements qualify. */
static const uint8_t addresses[DEV_COUNT] = {0x44U, 0x59U, 0x62U, 0x69U, 0x74U};
static const PhoenixChannel first[DEV_COUNT] = {CH_SHT_TEMP_C, CH_VOC_RAW, CH_CO2_PPM, CH_PM1, CH_CO_PPM};
static const unsigned count[DEV_COUNT] = {2U, 2U, 3U, 10U, 1U};
static const uint32_t warmup_ms[DEV_COUNT] = {30000U, 60000U, 60000U, 30000U, 60000U};
static const uint32_t periods_ms[DEV_COUNT] = {1000U, 1000U, 5000U, 1000U, 1000U};
#define REDISCOVER_MS 5000U
#define POWER_SETTLE_MS 1500U

uint8_t sensor_crc8(const uint8_t *data, size_t length)
{
    uint8_t crc = 0xFFU;
    for (size_t i = 0; i < length; ++i)
    {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8U; ++bit)
        {
            crc = (uint8_t)((unsigned)crc * 2U ^ ((crc & 0x80U) ? 0x31U : 0U));
        }
    }
    return crc;
}

static uint32_t now(const SensorManager *m) { return m->bus.now_ms(m->bus.context); }
static void schedule(SensorDeviceState *s, AcquisitionStep step, uint32_t t, uint32_t delay)
{
    s->step = step;
    s->wait_start_ms = t;
    s->wait_ms = delay;
}

static void invalidate(SensorManager *m, SensorDevice d, SampleQuality quality)
{
    for (unsigned i = 0; i < count[d]; ++i)
    {
        SensorSample *v = &m->raw.channel[(unsigned)first[d] + i];
        v->quality = quality;
        v->epoch = m->device[d].epoch;
    }
}

static void reset_gas_index(SensorManager *m)
{
    gas_index_init(&m->voc_algorithm, false);
    gas_index_init(&m->nox_algorithm, true);
    m->sgp_index_started = false;
    for (unsigned i = 0; i < 2U; ++i) m->gas_index[i] = (SensorSample){0};
}

static void fail(SensorManager *m, SensorDevice d, AcquisitionResult why)
{
    SensorDeviceState *s = &m->device[d];
    if (d == DEV_SGP41) reset_gas_index(m);
    s->last_result = why;
    ++s->errors;
    s->health = s->last_bus == BUS_NACK ? HEALTH_ABSENT : HEALTH_FAULT;
    s->initialized = false;
    s->has_sample = false;
    invalidate(m, d, s->health == HEALTH_ABSENT ? SAMPLE_MISSING : SAMPLE_FAULT);
    schedule(s, STEP_PROBE, now(m), REDISCOVER_MS);
}

static bool write_bytes(SensorManager *m, SensorDevice d, const uint8_t *buf, size_t n)
{
    m->device[d].last_bus = m->bus.write(m->bus.context, addresses[d], buf, n);
    if (m->device[d].last_bus == BUS_OK) { return true; }
    fail(m, d, ACQ_BUS);
    return false;
}

static bool read_bytes(SensorManager *m, SensorDevice d, uint8_t *buf, size_t n)
{
    m->device[d].last_bus = m->bus.read(m->bus.context, addresses[d], buf, n);
    if (m->device[d].last_bus == BUS_OK) { return true; }
    fail(m, d, ACQ_BUS);
    return false;
}

static bool command(SensorManager *m, SensorDevice d, uint16_t cmd)
{
    const uint8_t bytes[] = {(uint8_t)(cmd >> 8), (uint8_t)cmd};
    return write_bytes(m, d, bytes, sizeof(bytes));
}

static uint16_t word(const uint8_t *b) { return (uint16_t)((unsigned)b[0] * 256U + b[1]); }
static bool crc_words(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i += 3U)
    { if (sensor_crc8(b+i, 2U) != b[i+2U]) { return false; } }
    return true;
}

static void begin_measurements(SensorManager *m, SensorDevice d, uint32_t delay)
{
    SensorDeviceState *s = &m->device[d];
    s->initialized = true;
    s->started_ms = now(m);
    schedule(s, STEP_IDLE, s->started_ms, delay);
}

static void publish(SensorManager *m, SensorDevice d, const float *values, SampleQuality quality)
{
    SensorDeviceState *s = &m->device[d];
    const uint32_t t = now(m);
    if (quality != SAMPLE_OVERRANGE && elapsed_ms(t, s->started_ms) < warmup_ms[d])
    { quality = SAMPLE_WARMING; }
    /* Early CO is useful for trends, not clean-air commissioning. The
     * manufacturer requires more than five minutes on first power-up. */
    else if (d == DEV_CO && quality == SAMPLE_VALID &&
             elapsed_ms(t, s->started_ms) < 300000U)
    { quality = SAMPLE_DEGRADED; }
    if (quality == SAMPLE_VALID) { s->health = HEALTH_QUALIFIED; }
    else if (quality == SAMPLE_WARMING) { s->health = HEALTH_PREPARING; }
    else { s->health = HEALTH_DEGRADED; }
    for (unsigned i = 0; i < count[d]; ++i)
    {
        m->raw.channel[(unsigned)first[d] + i] = (SensorSample){values[i], t, s->epoch, quality};
    }
    s->has_sample = true;
    s->last_sample_ms = t;
    ++s->samples;
    s->last_result = quality == SAMPLE_OVERRANGE ? ACQ_RANGE : ACQ_OK;
}

static void next_period(SensorManager *m, SensorDevice d)
{
    SensorDeviceState *s = &m->device[d];
    /* Schedule from the command, not its reply, to avoid cadence drift. */
    schedule(s, STEP_IDLE, s->command_ms, periods_ms[d]);
}

static float clamp_rh(float rh) { return fminf(100.0f, fmaxf(0.0f, rh)); }
static bool compensation_pair(const SensorManager *m, PhoenixChannel t, PhoenixChannel rh)
{
    const SensorSample *a = &m->raw.channel[t], *b = &m->raw.channel[rh];
    const uint32_t time = now(m);
    return sample_usable(a->quality) && sample_usable(b->quality) &&
           elapsed_ms(time, a->sample_ms) <= phoenix_channel_config[t].stale_ms &&
           elapsed_ms(time, b->sample_ms) <= phoenix_channel_config[rh].stale_ms;
}

static void sgp_command(SensorManager *m)
{
    SensorDeviceState *s = &m->device[DEV_SGP41];
    float temp = 25.0f, rh = 50.0f;
    const CompensationSource previous = s->compensation;
    s->compensation = COMP_DEFAULT;
    if (compensation_pair(m, CH_SHT_TEMP_C, CH_SHT_RH_PCT))
    { temp = m->raw.channel[CH_SHT_TEMP_C].value; rh = m->raw.channel[CH_SHT_RH_PCT].value; s->compensation = COMP_SHT40; }
    else if (compensation_pair(m, CH_SCD_TEMP_C, CH_SCD_RH_PCT))
    { temp = m->raw.channel[CH_SCD_TEMP_C].value; rh = m->raw.channel[CH_SCD_RH_PCT].value; s->compensation = COMP_SCD41; }
    if (previous != s->compensation) reset_gas_index(m);
    const uint16_t r = (uint16_t)(clamp_rh(rh) * 65535.0f / 100.0f + 0.5f);
    const uint16_t t = (uint16_t)((fminf(130.0f, fmaxf(-45.0f, temp)) + 45.0f) * 65535.0f / 175.0f + 0.5f);
    s->conditioning = s->conditioning_count < 10U;
    uint8_t b[8] = {0x26U, s->conditioning ? 0x12U : 0x19U, (uint8_t)(r >> 8), (uint8_t)r, 0U, (uint8_t)(t >> 8), (uint8_t)t, 0U};
    b[4] = sensor_crc8(b+2, 2U); b[7] = sensor_crc8(b+5, 2U);
    if (write_bytes(m, DEV_SGP41, b, sizeof(b)))
    {
        if (s->conditioning) { ++s->conditioning_count; }
        schedule(s, STEP_REPLY, now(m), 50U);
    }
}

static void co_command(SensorManager *m, bool passive)
{
    const uint8_t mode[] = {0U, 0xFFU, 1U, 0x78U, 4U, 0U, 0U, 0U, 0U, 0x83U};
    const uint8_t read[] = {0U, 0xFFU, 1U, 0x86U, 0U, 0U, 0U, 0U, 0U, 0x79U};
    if (write_bytes(m, DEV_CO, passive ? mode : read, sizeof(mode)))
    { schedule(&m->device[DEV_CO], STEP_CO_REGISTER, now(m), 10U); }
}

static void start_device(SensorManager *m, SensorDevice d)
{
    switch (d)
    {
        case DEV_SHT40: begin_measurements(m, d, 0U); break;
        case DEV_SGP41: begin_measurements(m, d, 0U); break;
        case DEV_SCD41:
            if (command(m, d, 0x21B1U)) { begin_measurements(m, d, 5000U); }
            break;
        case DEV_SPS30:
        {
            uint8_t b[] = {0x00U, 0x10U, 0x03U, 0x00U, 0U};
            b[4] = sensor_crc8(b+2, 2U);
            if (write_bytes(m, d, b, sizeof(b))) { begin_measurements(m, d, 1000U); }
            break;
        }
        case DEV_CO: co_command(m, true); break;
        default: fail(m, d, ACQ_PROTOCOL); break;
    }
}

static void reset_device(SensorManager *m, SensorDevice d)
{
    SensorDeviceState *s = &m->device[d];
    if (d == DEV_SCD41 || d == DEV_SPS30 || d == DEV_SGP41)
    {
        const uint16_t cmd = d == DEV_SCD41 ? 0x3F86U : d == DEV_SPS30 ? 0x0104U : 0x3615U;
        /* Some devices NACK stop when already idle; allow start to verify.
         * SGP41 must positively accept heater-off before reconditioning. */
        s->last_bus = BUS_OK;
        uint8_t b[] = {(uint8_t)(cmd >> 8), (uint8_t)cmd};
        s->last_bus = m->bus.write(m->bus.context, addresses[d], b, sizeof(b));
        if (s->last_bus != BUS_OK && (s->last_bus != BUS_NACK || d == DEV_SGP41))
        { fail(m, d, ACQ_BUS); return; }
        schedule(s, STEP_START, now(m), d == DEV_SCD41 ? 500U : 30U);
    }
    else { schedule(s, STEP_START, now(m), 0U); }
}

static void issue_measurement(SensorManager *m, SensorDevice d)
{
    SensorDeviceState *s = &m->device[d];
    s->command_ms = now(m);
    switch (d)
    {
        case DEV_SHT40:
        {
            const uint8_t b = 0xFDU;
            if (write_bytes(m, d, &b, 1U)) { schedule(s, STEP_REPLY, now(m), 10U); }
            break;
        }
        case DEV_SGP41: sgp_command(m); break;
        case DEV_SCD41:
            if (command(m, d, 0xE4B8U)) { schedule(s, STEP_REPLY, now(m), 2U); }
            break;
        case DEV_SPS30:
            if (command(m, d, 0x0202U)) { schedule(s, STEP_REPLY, now(m), 0U); }
            break;
        case DEV_CO: co_command(m, false); break;
        default: break;
    }
}

static void read_sht(SensorManager *m)
{
    uint8_t b[6];
    if (!read_bytes(m, DEV_SHT40, b, sizeof(b))) { return; }
    if (!crc_words(b, sizeof(b))) { fail(m, DEV_SHT40, ACQ_CRC); return; }
    const float v[] = {-45.0f + 175.0f*(float)word(b)/65535.0f,
                       clamp_rh(-6.0f + 125.0f*(float)word(b+3)/65535.0f)};
    publish(m, DEV_SHT40, v, SAMPLE_VALID);
    next_period(m, DEV_SHT40);
}

static void read_sgp(SensorManager *m)
{
    SensorDeviceState *s = &m->device[DEV_SGP41];
    uint8_t b[6];
    const size_t n = s->conditioning ? 3U : 6U;
    if (!read_bytes(m, DEV_SGP41, b, n)) { return; }
    if (!crc_words(b, n)) { fail(m, DEV_SGP41, ACQ_CRC); return; }
    if (!s->conditioning)
    {
        const uint16_t voc = word(b), nox = word(b+3);
        if (voc == 0U || nox == 0U || voc >= 65000U || nox >= 65000U)
        { fail(m, DEV_SGP41, ACQ_RANGE); return; }
        const float v[] = {(float)voc, (float)nox};
        SampleQuality q = SAMPLE_DEGRADED;
        if (s->compensation != COMP_DEFAULT)
        {
            /* Reset the adaptive algorithm rather than inventing samples after a gap. */
            if (m->sgp_index_started &&
                elapsed_ms(s->command_ms, m->sgp_index_command_ms) > 1500U)
                reset_gas_index(m);
            m->sgp_index_started = true;
            m->sgp_index_command_ms = s->command_ms;
            int32_t vi = gas_index_process(&m->voc_algorithm, voc);
            int32_t ni = gas_index_process(&m->nox_algorithm, nox);
            q = vi > 0 && ni > 0 ? SAMPLE_VALID : SAMPLE_WARMING;
            m->gas_index[0] = (SensorSample){(float)vi, now(m), s->epoch, q};
            m->gas_index[1] = (SensorSample){(float)ni, now(m), s->epoch, q};
        }
        publish(m, DEV_SGP41, v, q);
    }
    next_period(m, DEV_SGP41);
}

static void read_ready(SensorManager *m, SensorDevice d)
{
    uint8_t b[3];
    SensorDeviceState *s = &m->device[d];
    if (!read_bytes(m, d, b, sizeof(b))) { return; }
    if (!crc_words(b, sizeof(b))) { fail(m, d, ACQ_CRC); return; }
    const uint16_t status = word(b);
    if (d == DEV_SPS30 && status > 1U) { fail(m, d, ACQ_PROTOCOL); return; }
    const bool ready = d == DEV_SCD41 ? (status & 0x07FFU) != 0U : status == 1U;
    if (ready) { schedule(s, STEP_DATA_COMMAND, now(m), 0U); return; }
    s->last_result = ACQ_NOT_READY;
    /* Poll briefly again, but never manufacture a fresh sample. */
    if (elapsed_ms(now(m), s->has_sample ? s->last_sample_ms : s->started_ms) >
        15000U)
    { fail(m, d, ACQ_NOT_READY); return; }
    schedule(s, STEP_IDLE, now(m), 200U);
}

static void read_scd(SensorManager *m)
{
    uint8_t b[9];
    if (!read_bytes(m, DEV_SCD41, b, sizeof(b))) { return; }
    if (!crc_words(b, sizeof(b))) { fail(m, DEV_SCD41, ACQ_CRC); return; }
    const float v[] = {(float)word(b), -45.0f + 175.0f*(float)word(b+3)/65535.0f,
                       100.0f*(float)word(b+6)/65535.0f};
    if (v[0] == 0.0f) { fail(m, DEV_SCD41, ACQ_RANGE); return; }
    publish(m, DEV_SCD41, v, SAMPLE_VALID);
    /* Specified CO2 accuracy range is separate from backup T/RH. */
    if (v[0] > 5000.0f) { m->raw.channel[CH_CO2_PPM].quality = SAMPLE_OVERRANGE; }
    else if (v[0] < 400.0f && m->raw.channel[CH_CO2_PPM].quality == SAMPLE_VALID)
    { m->raw.channel[CH_CO2_PPM].quality = SAMPLE_DEGRADED; m->device[DEV_SCD41].health = HEALTH_DEGRADED; }
    if (v[0] > 5000.0f) { m->device[DEV_SCD41].health = HEALTH_DEGRADED; m->device[DEV_SCD41].last_result = ACQ_RANGE; }
    next_period(m, DEV_SCD41);
}

static void read_sps(SensorManager *m)
{
    uint8_t b[60]; float v[10];
    _Static_assert(sizeof(float) == 4U, "SPS30 requires 32-bit float");
    if (!read_bytes(m, DEV_SPS30, b, sizeof(b))) { return; }
    if (!crc_words(b, sizeof(b))) { fail(m, DEV_SPS30, ACQ_CRC); return; }
    for (unsigned i = 0; i < 10U; ++i)
    {
        const uint8_t *p = b + i*6U;
        const uint32_t bits = ((uint32_t)word(p) << 16) | word(p+3);
        memcpy(&v[i], &bits, sizeof(bits));
        if (!isfinite(v[i]) || v[i] < 0.0f) { fail(m, DEV_SPS30, ACQ_RANGE); return; }
    }
    /* Cumulative mass bins should not decrease (small rounding tolerance). */
    for (unsigned i = 1; i < 4U; ++i)
    { if (v[i] + 0.01f < v[i-1U]) { fail(m, DEV_SPS30, ACQ_RANGE); return; } }
    publish(m, DEV_SPS30, v, SAMPLE_VALID);
    /* A high PM10 value does not invalidate the smaller mass bins. */
    for (unsigned i = 0; i < 4U; ++i)
    {
        if (v[i] >= 1000.0f)
        {
            m->raw.channel[(unsigned)CH_PM1 + i].quality = SAMPLE_OVERRANGE;
            m->device[DEV_SPS30].health = HEALTH_DEGRADED;
            m->device[DEV_SPS30].last_result = ACQ_RANGE;
        }
    }
    next_period(m, DEV_SPS30);
}

static void read_co(SensorManager *m)
{
    uint8_t b[9];
    SensorDeviceState *s = &m->device[DEV_CO];
    if (!read_bytes(m, DEV_CO, b, sizeof(b))) { return; }
    unsigned sum = 0U;
    for (unsigned i = 1U; i < 9U; ++i) { sum += b[i]; }
    if ((sum & 255U) != 0U) { fail(m, DEV_CO, ACQ_CRC); return; }
    if (b[0] != 0xFFU) { fail(m, DEV_CO, ACQ_PROTOCOL); return; }
    if (!s->initialized)
    {
        if (b[1] != 0x78U || b[2] != 1U) { fail(m, DEV_CO, ACQ_PROTOCOL); return; }
        begin_measurements(m, DEV_CO, 0U);
        return;
    }
    if (b[1] != 0x86U || b[4] != 4U || b[5] > 2U) { fail(m, DEV_CO, ACQ_PROTOCOL); return; }
    const float scale[] = {1.0f, 0.1f, 0.01f};
    const float v = (float)word(b+2) * scale[b[5]];
    publish(m, DEV_CO, &v, v >= 1000.0f ? SAMPLE_OVERRANGE : SAMPLE_VALID);
    next_period(m, DEV_CO);
}

static void service_device(SensorManager *m, SensorDevice d)
{
    SensorDeviceState *s = &m->device[d];
    switch (s->step)
    {
        case STEP_PROBE:
            s->last_bus = m->bus.probe(m->bus.context, addresses[d]);
            if (s->last_bus != BUS_OK) { fail(m, d, ACQ_BUS); break; }
            if (d == DEV_SGP41) reset_gas_index(m);
            ++s->epoch; s->conditioning_count = 0U; s->initialized = false;
            s->health = HEALTH_PREPARING; s->has_sample = false;
            invalidate(m, d, SAMPLE_WARMING);
            schedule(s, STEP_RESET, now(m), 0U);
            break;
        case STEP_RESET: reset_device(m, d); break;
        case STEP_START: start_device(m, d); break;
        case STEP_IDLE: issue_measurement(m, d); break;
        case STEP_REPLY:
            if (d == DEV_SHT40) { read_sht(m); }
            else if (d == DEV_SGP41) { read_sgp(m); }
            else if (d == DEV_CO) { read_co(m); }
            else { read_ready(m, d); }
            break;
        case STEP_DATA_COMMAND:
            if (command(m, d, d == DEV_SCD41 ? 0xEC05U : 0x0300U))
            { schedule(s, STEP_DATA_REPLY, now(m), d == DEV_SCD41 ? 2U : 0U); }
            break;
        case STEP_DATA_REPLY:
            if (d == DEV_SCD41) { read_scd(m); } else { read_sps(m); }
            break;
        case STEP_CO_REGISTER:
        {
            const uint8_t reg = 0U;
            if (write_bytes(m, d, &reg, 1U)) { schedule(s, STEP_REPLY, now(m), 0U); }
            break;
        }
        default: fail(m, d, ACQ_PROTOCOL); break;
    }
}

bool sensor_manager_init(SensorManager *m, SensorBus bus)
{
    if (!m || !bus.probe || !bus.write || !bus.read || !bus.now_ms) { return false; }
    memset(m, 0, sizeof(*m)); m->bus = bus;
    reset_gas_index(m);
    const uint32_t t = now(m);
    for (unsigned i = 0; i < DEV_COUNT; ++i)
    { schedule(&m->device[i], STEP_PROBE, t, POWER_SETTLE_MS); }
    return true;
}

void sensor_manager_service(SensorManager *m)
{
    const uint32_t t = now(m);
    for (unsigned offset = 0U; offset < DEV_COUNT; ++offset)
    {
        const unsigned i = (m->next_device + offset) % DEV_COUNT;
        SensorDeviceState *s = &m->device[i];
        if (elapsed_ms(t, s->wait_start_ms) >= s->wait_ms)
        {
            m->next_device = (i+1U) % DEV_COUNT;
            service_device(m, (SensorDevice)i);
            return;
        }
    }
}

void sensor_manager_snapshot(const SensorManager *m, SensorSnapshot *out)
{
    *out = m->raw;
    const uint32_t t = now(m);
    for (unsigned i = 0U; i < CH_COUNT; ++i)
    {
        SensorSample *v = &out->channel[i];
        if ((sample_usable(v->quality) || v->quality == SAMPLE_OVERRANGE) &&
            elapsed_ms(t, v->sample_ms) > phoenix_channel_config[i].stale_ms)
        { v->quality = SAMPLE_STALE; }
    }
}
