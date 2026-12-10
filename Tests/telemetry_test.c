#include "phoenix_telemetry.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    PhoenixTraceFrame f={0};
    f.frame_ok=true; f.no_fire_assessable=true; f.tie=true; f.output=PHOENIX_CLASS_A;
    f.state=DETECTOR_FIRE_EVIDENCE; f.families=10; f.reasons=10; f.assessable_mask=31;
    f.no_fire_score=4;
    for(unsigned i=0;i<CLASS_COUNT;i++) f.score[i]=19.2f;
    char buf[PHOENIX_TELEMETRY_MAX];
    assert(!phoenix_telemetry_encode(buf,8,1,&f,true));
    assert(!phoenix_telemetry_encode(NULL,sizeof(buf),1,&f,true));
    for(unsigned i=1;i<=2;i++) {
        f.frame_ms=i*1000;
        size_t n=phoenix_telemetry_encode(buf,sizeof(buf),i,&f,true);
        assert(n==strlen(buf) && n>0 && buf[n-1]=='\n');
        fputs(buf,stdout);
    }
    return 0;
}
