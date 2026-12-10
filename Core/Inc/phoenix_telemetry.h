#ifndef PHOENIX_TELEMETRY_H
#define PHOENIX_TELEMETRY_H
#include "field_policy.h"
/* Optional TX-only diagnostics on existing USART3; no dependency on receiver. */
#ifndef PHOENIX_TELEMETRY_ENABLED
#define PHOENIX_TELEMETRY_ENABLED 1
#endif
#define PHOENIX_TELEMETRY_MAX 160U
#define PHOENIX_RAW_LOG_MAX 1600U
/* Diagnostic CSV only; replaces PHX1 on the UART for this build. */
size_t phoenix_raw_log_encode(char *dst, size_t capacity, uint32_t seq,
    const PhoenixTraceFrame *frame);
/* ASCII PHX1 packet, CRC16-CCITT-FALSE, newline terminated. Returns bytes or 0. */
size_t phoenix_telemetry_encode(char *dst, size_t capacity, uint32_t seq,
    const PhoenixTraceFrame *frame, bool bench);
#endif
