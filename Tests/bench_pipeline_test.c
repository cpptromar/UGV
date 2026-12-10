#include "field_policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static PhoenixMonitor m;
static PhoenixPipeline p;
static FieldStartup start;
static FieldAdvisory a;
static const float normal[CH_COUNT]={23,45,28000,15000,500,25,43,2,3,4,5,2,4,6,8,10,0.6f,9};
static SensorSnapshot sample(unsigned n, bool degraded) {
    SensorSnapshot s={0};
    for(unsigned i=0;i<CH_COUNT;i++) {
        unsigned t=(i==CH_CO2_PPM||i==CH_SCD_TEMP_C||i==CH_SCD_RH_PCT)?n-n%5U:n;
        s.channel[i]=(SensorSample){normal[i],t*1000U,1U,SAMPLE_VALID};
    }
    if(degraded) s.channel[CH_CO_PPM].quality=SAMPLE_DEGRADED;
    return s;
}
static void reset(void) {
    phoenix_pipeline_init(&p); phoenix_monitor_init(&m,1234U);
    field_advisory_init(&a); field_startup_init(&start,false);
}
static void step(unsigned n, SensorSnapshot s, bool reactive) {
    bool auth=field_startup_permission(&start,&s,n*1000U,false);
    DetectorInputs in={.clean_authorized=auth,.gas_index_ready=true,.reactive_index=reactive,.reference_return=start.finished&&!start.locked};
    assert(phoenix_pipeline_step(&p,&s,n*1000U));
    assert(phoenix_monitor_step(&m,&p,&s,in));
    field_startup_observe(&start,m.detector.decision.state,m.detector.decision.reasons,false,true);
    field_advisory_step(&a,&m,&start,true,false);
}
static PhoenixOutput out(void) { return field_advisory_output(&a,&start,m.detector.decision.state,false,false,true); }
int main(void) {
    reset();
    for(unsigned n=0;n<62;n++)step(n,sample(n,false),false);
    assert(start.finished); assert(out()==PHOENIX_CLEAR);
    for(unsigned n=62;n<75;n++) {
        SensorSnapshot s=sample(n,false);
        s.channel[CH_PM25].quality=SAMPLE_OVERRANGE;s.channel[CH_PM25].value=1100;
        step(n,s,true);
        assert(m.detector.decision.families&EVIDENCE_PM);
        assert(out()==PHOENIX_CLASS_A); assert(a.assessable_mask==31U);
    }
    assert(m.detector.decision.state==DETECTOR_FIRE_EVIDENCE);
    assert(!a.ratio_available && a.bench_tie);
    printf("Integrated no-ratio smoke: N %.1f, A %.1f, GPIO %d\n",a.no_fire_score,a.score[0],out());
    for(unsigned n=75;n<145;n++)step(n,sample(n,false),false);
    assert(out()==PHOENIX_CLEAR);
    reset();
    for(unsigned n=60;n<75;n++) step(n,sample(n,true),false);
    assert(!start.locked && out()==PHOENIX_CLEAR);
    for(unsigned n=75;n<90;n++) {
        SensorSnapshot s=sample(n,true);s.channel[CH_PM25].quality=SAMPLE_OVERRANGE;s.channel[CH_PM25].value=1100;
        step(n,s,true);assert(out()==PHOENIX_CLASS_A);
    }
    puts("PASS: integrated pipeline smoke without ratio, degraded CO, recovery");
    reset();
    for(unsigned n=0;n<62;n++)step(n,sample(n,false),false);
    for(unsigned n=62;n<75;n++) {
        SensorSnapshot s=sample(n,false);
        s.channel[CH_CO2_PPM].value=650;
        s.channel[CH_SHT_TEMP_C].value=28;
        step(n,s,false);
        assert(!(m.detector.decision.families&EVIDENCE_PM));
    }
    assert(m.detector.decision.state==DETECTOR_FIRE_EVIDENCE);
    assert(out()==PHOENIX_CLASS_B && a.score[1]>a.score[0]);
#if PHOENIX_BENCH_PROFILES
    assert(a.score[1]>a.score[4]); /* provisional profile separates these test vectors */
#else
    assert(a.bench_tie);
#endif
    printf("Low-PM carbon+heat: N %.1f A %.1f B %.1f K %.1f GPIO %d\n",a.no_fire_score,a.score[0],a.score[1],a.score[4],out());
    reset();
    for(unsigned n=0;n<62;n++)step(n,sample(n,false),false);
    for(unsigned n=62;n<75;n++)step(n,sample(n,false),true);
    assert(m.detector.decision.state!=DETECTOR_FIRE_EVIDENCE);
    puts("PASS: low-PM confirmation and isolated VOC rejection (detector state)");
    static PhoenixTrace trace;
    SensorSample gas[2]={{150,74000,1,SAMPLE_VALID},{3,74000,1,SAMPLE_VALID}};
    for(unsigned n=0;n<20;n++) {
        SensorSnapshot s=sample(n,false);
        field_trace_append(&trace,&s,gas,&m,&a,out(),n*1000U,true);
    }
    assert(trace.count==PHOENIX_TRACE_DEPTH && trace.total==20 && trace.head==4);
    assert(trace.frames[3].frame_ms==19000 && trace.frames[4].frame_ms==4000);
    assert(trace.frames[3].gas_index[0].value==150 && trace.frames[3].output==out());
    printf("PASS: trace ring wrap, raw and decision capture; bytes=%zu\n",sizeof(trace));
}
