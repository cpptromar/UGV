#include "main.h"
#include "i2c.h"
#include "phoenix_app.h"
#include "fire_classifier.h"
#include "field_policy.h"
#include "field_storage.h"
#include "phoenix_stm32_bus.h"
#include "phoenix_pipeline.h"
#include "phoenix_config.h"
#include "detector_config.h"
#include "classifier_config.h"
#include "output_manager.h"
#include "phoenix_telemetry.h"
#if PHOENIX_TELEMETRY_ENABLED
#include "usart.h"
#endif
#include <math.h>
#include <stdio.h>
#include <string.h>

#define LCD_ADDRESS (0x27U << 1)
#define LCD_BACKLIGHT 0x08U
#define LCD_ENABLE 0x04U
#define LCD_RS 0x01U
#define LCD_REFRESH_MS 1000U

/* Static storage also makes the data available in CubeIDE's debugger. */
static SensorManager manager;
static PhoenixPipeline pipeline;
static SensorSnapshot raw;
static PhoenixMonitor monitor;
static FireClassifier classifier;
static bool frame_ok;
static uint32_t boot_ms;
static FieldStartup startup;
static StorageStatus storage;
static PhoenixOutput output;
static bool save_attempted;
static FieldReport report;
static FieldAdvisory advisory;
static bool preparing_now;
/* Inspect in CubeIDE Expressions after halting. */
PhoenixTrace phoenix_trace;
/* Debugger-visible pin readback; no additional wiring or blocking I/O. */
volatile PhoenixOutput phoenix_gpio_commanded;
volatile PhoenixOutput phoenix_gpio_observed;
volatile uint32_t phoenix_gpio_mismatch_count;

static void set_output(PhoenixOutput code)
{
    output = code;
    phoenix_gpio_commanded = code;
    GPIOB->BSRR = phoenix_gpio_bsrr(code);
}

static bool sensors_preparing(uint32_t now)
{
    /* Preparation ends after the nominal cold-start interval. A sensor
     * that never qualifies must not leave the system in warmup forever. */
    if (elapsed_ms(now, boot_ms) >= 60000U) return false;
    for (unsigned i = 0U; i < DEV_COUNT; ++i)
    {
        SensorHealth h = manager.device[i].health;
        if (h != HEALTH_QUALIFIED && h != HEALTH_DEGRADED) return true;
    }
    return false;
}

static bool started;
static uint32_t frame_ms;
static uint32_t page_ms;
static char screen[2][17];
static uint8_t lcd_step, lcd_pos;
static uint32_t lcd_last_ms, lcd_wait_ms;
static bool lcd_pending;

static bool lcd_nibble(uint8_t value, bool data)
{
    const uint8_t b = (uint8_t)((value & 0xF0U) | LCD_BACKLIGHT |
                                (data ? LCD_RS : 0U));
    /* Match the individual enable pulses used in the original LCD test. */
    uint8_t high = (uint8_t)(b | LCD_ENABLE);
    uint8_t low = b;
    if (HAL_I2C_Master_Transmit(&hi2c1, LCD_ADDRESS, &high, 1U, 50U) != HAL_OK)
        return false;
    HAL_Delay(1U);
    if (HAL_I2C_Master_Transmit(&hi2c1, LCD_ADDRESS, &low, 1U, 50U) != HAL_OK)
        return false;
    HAL_Delay(1U);
    return true;
}

static bool lcd_byte(uint8_t value, bool data)
{
    return lcd_nibble(value, data) && lcd_nibble((uint8_t)(value << 4), data);
}

/* W = warming, V = valid, D = degraded, O = overrange,
 * F = fault, S = stale, - = missing. A warmup value is for display only. */
static char quality_char(SampleQuality q)
{
    static const char flags[] = "-WVDOFS";
    return (unsigned)q < sizeof(flags)-1U ? flags[q] : '?';
}

static bool gas_index_valid(unsigned i, uint32_t now)
{
    const SensorSample *s = &manager.gas_index[i];
    return s->quality == SAMPLE_VALID && s->value >= 1.0f && s->value <= 500.0f &&
           elapsed_ms(now, s->sample_ms) <= 3000U &&
           s->epoch == manager.device[DEV_SGP41].epoch &&
           sample_usable(raw.channel[CH_VOC_RAW].quality);
}

/* Integer display of live readings; no float printf dependency. */
static void display_value(char *dst, size_t n, const SensorSample *s, uint32_t now, uint32_t stale)
{
    if (elapsed_ms(now, s->sample_ms) > stale || !isfinite(s->value) || s->value < 0.0f)
        (void)snprintf(dst,n,"--");
    else if (s->quality == SAMPLE_OVERRANGE) (void)snprintf(dst,n,"OVR");
    else if (!sample_usable(s->quality) && s->quality != SAMPLE_WARMING)
        (void)snprintf(dst,n,"--");
    else if (s->value > 99999.0f) (void)snprintf(dst,n,"HIGH");
    else (void)snprintf(dst,n,"%u",(unsigned)(s->value + 0.5f));
}

/* A single status screen: TGNPC health, real GPIO, live flags and report. */
static void make_page(void)
{
    static const PhoenixChannel primary[DEV_COUNT] =
        {CH_SHT_TEMP_C, CH_VOC_RAW, CH_CO2_PPM, CH_PM25, CH_CO_PPM};
    char flags[DEV_COUNT + 1U];
    for (unsigned i = 0U; i < DEV_COUNT; ++i)
    {
        SampleQuality q = raw.channel[primary[i]].quality;
        /* Show effective processing health when it differs from raw health. */
        if (frame_ok && sample_usable(q))
        {
            const ChannelFeatures *f = &monitor.features.channel[primary[i]];
            if (!f->raw.valid) q = f->quality == SAMPLE_STALE ? SAMPLE_STALE : SAMPLE_FAULT;
            else if (f->raw.degraded) q = SAMPLE_DEGRADED;
        }
        flags[i] = quality_char(q);
    }
    flags[DEV_COUNT] = '\0';
    const DetectorDecision *d = &monitor.detector.decision;
    const char *label = field_report_text(&report, d, frame_ok, startup.locked, preparing_now);
    char estimate[10];
#if PHOENIX_BENCH_RANKING
    static const char codes[] = "-WNABCDK";
    const char lead = codes[(unsigned)output & 7U];
    (void)snprintf(screen[0], sizeof(screen[0]), "B:%s %c G%u%u%u  ", flags, lead,
                   (unsigned)((output >> 2) & 1U), (unsigned)((output >> 1) & 1U),
                   (unsigned)(output & 1U));
    const float best = output == PHOENIX_CLEAR ? advisory.no_fire_score :
        output >= PHOENIX_CLASS_A ? advisory.score[(unsigned)output-PHOENIX_CLASS_A] : 0.0f;
    if (advisory.bench_no_data) label = "NO DATA";
    else if (output >= PHOENIX_CLEAR)
    {
        (void)snprintf(estimate,sizeof(estimate),"%c%s %u%%",lead,advisory.bench_tie ? " T" : "?",
                       (unsigned)(best+0.5f));
        label = estimate;
    }
#else
    (void)snprintf(screen[0], sizeof(screen[0]), "TGNPC:%s G%u%u%u", flags,
                   (unsigned)((output >> 2) & 1U), (unsigned)((output >> 1) & 1U),
                   (unsigned)(output & 1U));
    if (frame_ok && advisory.assessable_mask != 0U && (d->families & EVIDENCE_PM) == 0U)
    {
        unsigned i = advisory.leading == PHOENIX_CLASS_A ? 0U : 1U;
        (void)snprintf(estimate, sizeof(estimate), "%s%u", i == 0U ? (output == PHOENIX_CLASS_A ? "A? " : "A~ ") : "B/K? ",
                       (unsigned)(advisory.score[i]+0.5f));
        label = estimate;
    }
#endif
    if (phoenix_gpio_commanded != phoenix_gpio_observed) label = "GPIO ERR";
    /* Every other page is status/flags, so a smoke alert remains visible. */
    const uint32_t now = HAL_GetTick();
    const unsigned phase = (elapsed_ms(now, boot_ms)/2500U)%14U;
    if (frame_ok && (phase == 7U || phase == 9U || phase == 11U || phase == 13U))
    {
        char x[8], y[8];
        const char marker = d->state == DETECTOR_FIRE_EVIDENCE ? 'F' :
            ((d->families & EVIDENCE_PM) ? 'S' : '?');
        if (phase == 7U)
        {
            display_value(x,sizeof(x),&raw.channel[CH_PM25],now,phoenix_channel_config[CH_PM25].stale_ms);
            display_value(y,sizeof(y),&raw.channel[CH_CO_PPM],now,phoenix_channel_config[CH_CO_PPM].stale_ms);
            (void)snprintf(screen[1],sizeof(screen[1]),"%c P:%.4s CO:%.4s",marker,x,y);
        }
        else if (phase == 9U)
        {
            display_value(x,sizeof(x),&raw.channel[CH_CO2_PPM],now,phoenix_channel_config[CH_CO2_PPM].stale_ms);
            (void)snprintf(screen[1],sizeof(screen[1]),"%c CO2:%.5s ppm",marker,x);
        }
        else if (phase == 11U)
        {
            if (gas_index_valid(0U,now)) display_value(x,sizeof(x),&manager.gas_index[0],now,3000U); else strcpy(x,"--");
            if (gas_index_valid(1U,now)) display_value(y,sizeof(y),&manager.gas_index[1],now,3000U); else strcpy(y,"--");
            (void)snprintf(screen[1],sizeof(screen[1]),"%c V:%.3s X:%.3s",marker,x,y);
        }
        else
            (void)snprintf(screen[1],sizeof(screen[1]),"%c %.14s",marker,advisory.ratio_status ? advisory.ratio_status : "NO FRAME");
    }
    else if ((frame_ok || PHOENIX_BENCH_RANKING) && (phase == 1U || phase == 3U || phase == 5U))
    {
        static const char names[] = "ABCDK";
        char left[8], right[8];
        unsigned i = phase-1U;
        if (i == 0U)
        {
            if (advisory.no_fire_assessable)
                (void)snprintf(left,sizeof(left),"N:%u%%",(unsigned)(advisory.no_fire_score+0.5f));
            else (void)snprintf(left,sizeof(left),"N: --");
        }
        else if (advisory.assessable_mask & (1U<<(i-1U)))
            (void)snprintf(left,sizeof(left),"%c:%u%%",names[i-1U],(unsigned)(advisory.score[i-1U]+0.5f));
        else (void)snprintf(left,sizeof(left),"%c: --",names[i-1U]);
        if (advisory.assessable_mask & (1U<<i))
            (void)snprintf(right,sizeof(right),"%c:%u%%",names[i],(unsigned)(advisory.score[i]+0.5f));
        else (void)snprintf(right,sizeof(right),"%c: --",names[i]);
        const char marker = d->state == DETECTOR_FIRE_EVIDENCE ? 'F' :
            ((d->families & EVIDENCE_PM) ? 'S' : (d->state == DETECTOR_CLEAR ? 'N' : '?'));
        (void)snprintf(screen[1],sizeof(screen[1]),"%c %-6.6s %-6.6s",marker,left,right);
    }
    else if (frame_ok || PHOENIX_BENCH_RANKING)
        (void)snprintf(screen[1], sizeof(screen[1]), "%-9.9s F:%04X", label,
                       (unsigned)(d->reasons & 0xFFFFU));
    else
        (void)snprintf(screen[1], sizeof(screen[1]), "%-9.9s F:----", label);
    /* Fill the whole 16-column row; do not write a C string terminator as
     * an LCD character or leave characters from an earlier longer page. */
    for (unsigned row=0U; row<2U; ++row)
    {
        size_t n = strlen(screen[row]);
        while (n < 16U) screen[row][n++] = ' ';
        screen[row][16] = '\0';
    }
    lcd_pos = 0U;
    lcd_pending = true;
}

/* One LCD character or command per call. A missing LCD is retried every 5 s. */
static void lcd_service(uint32_t now)
{
    if (elapsed_ms(now, lcd_last_ms) < lcd_wait_ms) return;
    bool ok = true;
    lcd_wait_ms = 2U;
    switch (lcd_step)
    {
        case 0:
            ok = HAL_I2C_IsDeviceReady(&hi2c1, LCD_ADDRESS, 2U, 30U) == HAL_OK;
            lcd_wait_ms = 50U;
            break;
        case 1: ok = lcd_nibble(0x30U, false); lcd_wait_ms = 5U; break;
        case 2: case 3: ok = lcd_nibble(0x30U, false); break;
        case 4: ok = lcd_nibble(0x20U, false); break;
        case 5: ok = lcd_byte(0x28U, false); break;
        case 6: ok = lcd_byte(0x0CU, false); break;
        case 7: ok = lcd_byte(0x06U, false); break;
        case 8: ok = lcd_byte(0x01U, false); lcd_wait_ms = 3U; break;
        default:
            if (!lcd_pending) return;
            if (lcd_pos == 0U) ok = lcd_byte(0x80U, false);
            else if (lcd_pos == 17U) ok = lcd_byte(0xC0U, false);
            else
            {
                unsigned row = lcd_pos < 17U ? 0U : 1U;
                unsigned col = row == 0U ? lcd_pos-1U : lcd_pos-18U;
                ok = lcd_byte((uint8_t)screen[row][col], true);
            }
            if (++lcd_pos >= 34U) lcd_pending = false;
            break;
    }
    if (!ok)
    {
        lcd_step = 0U;
        lcd_wait_ms = 5000U;
        lcd_pending = false;
    }
    else if (lcd_step < 9U)
    {
        ++lcd_step;
        if (lcd_step == 9U) make_page();
    }
    lcd_last_ms = HAL_GetTick();
}

bool phoenix_app_init(void)
{
    set_output(PHOENIX_INACTIVE);
    started = sensor_manager_init(&manager, phoenix_stm32_bus(&hi2c1));
    phoenix_pipeline_init(&pipeline);
    phoenix_monitor_init(&monitor, field_board_identity());
    storage = field_load_reference(&monitor.baseline);
    fire_classifier_init(&classifier);
    const bool fault_reset = (RCC->CSR & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF |
                                          RCC_CSR_SFTRSTF)) != 0U;
    RCC->CSR |= RCC_CSR_RMVF;
    field_startup_init(&startup, fault_reset || storage == STORAGE_INVALID);
    save_attempted = false;
    frame_ok = false;
    boot_ms = HAL_GetTick();
    frame_ms = boot_ms;
    page_ms = frame_ms;
    field_report_init(&report);
    field_advisory_init(&advisory);
    memset(&phoenix_trace,0,sizeof(phoenix_trace));
    phoenix_gpio_mismatch_count = 0U;
    phoenix_gpio_observed = phoenix_gpio_decode(GPIOB->IDR);
#if PHOENIX_BENCH_RANKING
    field_advisory_step(&advisory, &monitor, &startup, false, true);
#endif
    preparing_now = true;
    lcd_step = 0U;
    lcd_last_ms = frame_ms;
    lcd_wait_ms = 0U;
    lcd_pending = false;
#if PHOENIX_BENCH_RANKING
    if (started) set_output(PHOENIX_WARMUP);
#else
    if (started && !startup.locked) set_output(PHOENIX_WARMUP);
#endif
    return started;
}

void phoenix_app_service(void)
{
    if (!started) { set_output(PHOENIX_INACTIVE); return; }
    if (elapsed_ms(HAL_GetTick(), boot_ms) < 1500U) return;
    lcd_service(HAL_GetTick());
    sensor_manager_service(&manager);
    uint32_t now = HAL_GetTick();
    if (elapsed_ms(now, frame_ms) >= HISTORY_PERIOD_MS)
    {
        sensor_manager_snapshot(&manager, &raw);
        now = HAL_GetTick();
        frame_ms = now;
        const bool preparing = sensors_preparing(now);
        preparing_now = preparing;
        const bool authorized = field_startup_permission(&startup, &raw, now, preparing);
        const bool reactive_index =
            (gas_index_valid(0U, now) && manager.gas_index[0].value >= DETECTOR_VOC_INDEX) ||
            (gas_index_valid(1U, now) && manager.gas_index[1].value >= DETECTOR_NOX_INDEX);
        const DetectorInputs inputs = {authorized, preparing, false, reactive_index,
                                       gas_index_valid(0U, now) && gas_index_valid(1U, now),
                                       startup.finished && !startup.locked};
        frame_ok = phoenix_pipeline_step(&pipeline, &raw, now) &&
                   phoenix_monitor_step(&monitor, &pipeline, &raw, inputs) &&
                   fire_classifier_step(&classifier, &monitor, NULL);
        if (!frame_ok) fire_classifier_init(&classifier);
        const bool index_fresh =
            (gas_index_valid(0U, now) && manager.gas_index[0].value >= DETECTOR_VOC_INDEX &&
             elapsed_ms(now, manager.gas_index[0].sample_ms) < HISTORY_PERIOD_MS) ||
            (gas_index_valid(1U, now) && manager.gas_index[1].value >= DETECTOR_NOX_INDEX &&
             elapsed_ms(now, manager.gas_index[1].sample_ms) < HISTORY_PERIOD_MS);
        const bool reactive_fresh = index_fresh ||
            (monitor.features.channel[CH_VOC_RAW].fresh || monitor.features.channel[CH_NOX_RAW].fresh);
        field_report_step(&report, &monitor.features, &monitor.detector.decision,
                          &classifier.decision, frame_ok, preparing, reactive_fresh);
        field_startup_observe(&startup, monitor.detector.decision.state,
                              monitor.detector.decision.reasons, preparing, frame_ok);
        field_advisory_step(&advisory, &monitor, &startup, frame_ok, preparing);
        set_output(field_advisory_output(&advisory, &startup,
                   monitor.detector.decision.state, preparing, authorized, frame_ok));
        if (frame_ok && startup.finished && storage == STORAGE_EMPTY && !save_attempted &&
            monitor.baseline.local_qualified)
        {
            save_attempted = true;
#if !PHOENIX_BENCH_RANKING
            set_output(PHOENIX_INACTIVE);
#endif
            storage = field_save_reference(&monitor.baseline) ? STORAGE_VALID : STORAGE_INVALID;
            if (storage == STORAGE_INVALID) startup.locked = true;
        }
        /* Read the actual pin levels after the output write. This is a
         * diagnostic, not proof of receiver wiring or a safety interlock. */
        __DSB();
        phoenix_gpio_observed = phoenix_gpio_decode(GPIOB->IDR);
        if (phoenix_gpio_observed != phoenix_gpio_commanded)
            ++phoenix_gpio_mismatch_count;
        /* Capture the final commanded GPIO state, including storage-related overrides. */
        field_trace_append(&phoenix_trace,&raw,manager.gas_index,&monitor,&advisory,output,now,frame_ok);
#if PHOENIX_TELEMETRY_ENABLED
        static char packet[PHOENIX_RAW_LOG_MAX];
        unsigned idx=(phoenix_trace.head+PHOENIX_TRACE_DEPTH-1U)%PHOENIX_TRACE_DEPTH;
        size_t len=phoenix_raw_log_encode(packet,sizeof(packet),phoenix_trace.total,
            &phoenix_trace.frames[idx]);
        if (len) (void)HAL_UART_Transmit(&huart3,(uint8_t *)packet,(uint16_t)len,200U);
#endif
    }
    if (!lcd_pending && elapsed_ms(now, page_ms) >= LCD_REFRESH_MS)
    {
        page_ms = now;
        make_page();
    }
}
