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
    for(unsigned n=60;n<75;n++) step(n,sample(n,true),false);
    assert(a.quiet_co2_valid); assert(!start.locked); assert(!m.baseline.local_qualified); assert(out()==PHOENIX_INACTIVE);
    unsigned published=0;
    for(unsigned n=75;n<90;n++) {
        SensorSnapshot s=sample(n,true);
        s.channel[CH_PM25].value=1100; s.channel[CH_PM25].quality=SAMPLE_OVERRANGE;
        s.channel[CH_CO_PPM].value=12; s.channel[CH_CO2_PPM].value=600;
        step(n,s,true);
        assert(m.detector.decision.families&EVIDENCE_PM);
        assert(m.detector.decision.families&EVIDENCE_CARBON);
        assert(a.provisional_ratio); assert(a.assessable_mask==3U);
        assert(a.ratio_available); assert(!strcmp(a.ratio_status,"RATIO READY"));
        if(out()==PHOENIX_CLASS_A) published++;
    }
    assert(published>0); assert(a.score[0]<50); assert(m.detector.decision.state==DETECTOR_FIRE_EVIDENCE);
    printf("Early degraded CO + overrange PM: A %.2f, B %.2f, N %.2f, GPIO %d\n",a.score[0],a.score[1],a.no_fire_score,out());
    SensorSnapshot bad=sample(90,true); bad.channel[CH_CO_PPM].quality=SAMPLE_FAULT;
    bad.channel[CH_PM25].quality=SAMPLE_OVERRANGE; step(90,bad,true);
    assert(out()==PHOENIX_INACTIVE); assert(a.assessable_mask==0);
    assert(!strcmp(a.ratio_status,"GAS INVALID"));
    reset();
    for(unsigned n=0;n<62;n++)step(n,sample(n,false),false);
    assert(start.finished); assert(out()==PHOENIX_CLEAR); assert(a.no_fire_score==100);
    for(unsigned n=62;n<75;n++){
        SensorSnapshot s=sample(n,false); s.channel[CH_PM25].quality=SAMPLE_OVERRANGE;s.channel[CH_PM25].value=1100;
        step(n,s,true);
        assert(m.detector.decision.families&EVIDENCE_PM);
        assert(out()==PHOENIX_INACTIVE);
    }
    assert(m.detector.decision.state==DETECTOR_FIRE_EVIDENCE);
    assert(a.no_fire_score==25); assert(!a.assessable_mask);
    assert(!a.ratio_available); assert(!strcmp(a.ratio_status,"LOW CO2 RISE"));
    puts("Reproduced smoke+reactive without gas rise: N only, LOW CO2 RISE, GPIO unresolved.");
    for(unsigned n=75;n<145;n++)step(n,sample(n,false),false);
    assert(out()==PHOENIX_CLEAR);
    puts("PASS: 9 ppm commissioning, early provisional ratio, below-50 A advisory, saturated PM+VOC detection, invalid withdrawal, recovery.");
}
