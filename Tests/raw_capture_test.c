#include "phoenix_telemetry.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    PhoenixTraceFrame f={0}; f.frame_ok=true; f.frame_ms=10000; f.output=PHOENIX_CLASS_A;
    f.state=DETECTOR_FIRE_EVIDENCE; f.no_fire_score=4; f.score[0]=54.42f;
    f.raw.channel[CH_CO_PPM]=(SensorSample){9,10000,2,SAMPLE_DEGRADED};
    f.raw.channel[CH_PM25]=(SensorSample){1100,10000,3,SAMPLE_OVERRANGE};
    f.raw.channel[CH_CO2_PPM]=(SensorSample){NAN,5000,4,SAMPLE_MISSING};
    char buf[PHOENIX_RAW_LOG_MAX];
    assert(!phoenix_raw_log_encode(buf,8,1,&f));
    size_t n=phoenix_raw_log_encode(buf,sizeof buf,1,&f);
    assert(n>0 && n==strlen(buf));fputs(buf,stdout);
    /* Change the payload but retain the original CRC; decoder must reject. */
    buf[5]='9';fputs(buf,stdout);
    return 0;
}
