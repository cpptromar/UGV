#include "field_policy.h"
#include "output_manager.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static PhoenixMonitor m;
static FieldAdvisory a;
static FieldStartup start;
static void validate(void) {
    float sum=a.no_fire_score, best=a.no_fire_score;
    assert(a.no_fire_assessable && a.assessable_mask==31U);
    for(unsigned i=0;i<CLASS_COUNT;i++) {
        assert(isfinite(a.score[i]) && a.score[i]>=0 && a.score[i]<=100);
        sum+=a.score[i]; best=fmaxf(best,a.score[i]);
    }
    assert(fabsf(sum-100)<0.001f);
    PhoenixOutput o=field_advisory_output(&a,&start,m.detector.decision.state,false,false,true);
    if (a.bench_no_data) { assert(o==PHOENIX_INACTIVE); return; }
    assert(o>=PHOENIX_CLEAR && o<=PHOENIX_CLASS_K && o==a.leading);
    float winner=o==PHOENIX_CLEAR?a.no_fire_score:a.score[o-PHOENIX_CLASS_A];
    assert(fabsf(best-winner)<0.001f);
    uint32_t bsrr=phoenix_gpio_bsrr(o);
    unsigned pins=((o&1U)<<2U)|(o&2U)|((o&4U)>>2U);
    assert((bsrr&7U)==pins && ((bsrr>>16U)&7U)==(7U&~pins));
    assert(phoenix_gpio_decode(pins | 0xFFF8U)==o);
}
static void sensor(PhoenixChannel c,float value,SampleQuality q) {
    m.features.channel[c].quality=q;
    m.features.channel[c].raw=(FeatureValue){value,sample_usable(q),q==SAMPLE_DEGRADED};
}
static void reset(void) {
    memset(&m,0,sizeof(m)); field_advisory_init(&a); field_startup_init(&start,false);
    m.detector.decision.state=DETECTOR_SUSPECT;
}
static void run(bool ok) { field_advisory_step(&a,&m,&start,ok,false);validate(); }
int main(void) {
    reset();run(false);assert(a.bench_no_data&&a.bench_tie&&a.leading==PHOENIX_CLEAR);
    assert(field_advisory_output(&a,&start,DETECTOR_FAULT,true,false,false)==PHOENIX_WARMUP);
    assert(field_advisory_output(&a,&start,DETECTOR_FAULT,false,false,false)==PHOENIX_INACTIVE);
    for (unsigned i=0;i<8U;i++) {
        uint32_t b=phoenix_gpio_bsrr((PhoenixOutput)i);
        assert(phoenix_gpio_decode(b&7U)==(PhoenixOutput)i);
        assert(((b>>16U)&7U)==(7U&~(b&7U)));
    }
    puts("PASS: all eight physical pin encodings and no-data output");
    for(unsigned mask=0;mask<32;mask++) {
        reset();
        if(mask&1) sensor(CH_SHT_TEMP_C,23,SAMPLE_VALID);
        if(mask&2) sensor(CH_VOC_RAW,28000,SAMPLE_VALID);
        if(mask&4) sensor(CH_CO2_PPM,500,SAMPLE_VALID);
        if(mask&8) sensor(CH_PM25,1100,SAMPLE_OVERRANGE);
        if(mask&16) sensor(CH_CO_PPM,9,SAMPLE_DEGRADED);
        if(mask&8) m.detector.decision.families=EVIDENCE_PM;
        run(true);
        if(mask&8) assert(a.leading==PHOENIX_CLASS_A && a.bench_tie);
    }
    puts("PASS: all 32 device availability combinations, normalized scores, argmax and GPIO BSRR");
    reset();sensor(CH_PM25,1100,SAMPLE_OVERRANGE);sensor(CH_VOC_RAW,27000,SAMPLE_VALID);
    m.detector.decision.families=EVIDENCE_PM|EVIDENCE_REACTIVE;run(true);
    assert(a.leading==PHOENIX_CLASS_A&&a.bench_tie&&!a.ratio_available);
    printf("PM+gas no ratio: N %.1f A %.1f B %.1f C %.1f D %.1f K %.1f GPIO %d (tie)\n",a.no_fire_score,a.score[0],a.score[1],a.score[2],a.score[3],a.score[4],a.leading);
    sensor(CH_CO_PPM,12,SAMPLE_DEGRADED);sensor(CH_CO2_PPM,600,SAMPLE_VALID);
    m.features.co_co2_observed_ratio=(FeatureValue){0.03f,true,false};m.features.gas_ratio_mature=true;
    run(true);assert(a.leading==PHOENIX_CLASS_A&&!a.bench_tie);
    m.features.co_co2_observed_ratio.value=0.001f;run(true);
    assert(a.leading==PHOENIX_CLASS_B&&a.bench_tie);
    puts("PASS: ratio-based A and B/K tie, no ratio required for GPIO");
    for(unsigned i=2;i<8;i++) {a.published=(PhoenixOutput)i;assert(field_advisory_output(&a,&start,DETECTOR_SUSPECT,false,false,true)==(PhoenixOutput)i);}
    puts("PASS: all six output codes accepted (interface test, not class discrimination)");
    reset();sensor(CH_PM25,60,SAMPLE_VALID);sensor(CH_VOC_RAW,27000,SAMPLE_VALID);
    m.features.particles.pm25_fraction=(FeatureValue){0.8f,true,false};
    m.detector.decision.families=EVIDENCE_PM|EVIDENCE_REACTIVE;
    run(true);assert(a.leading==PHOENIX_CLASS_A&&!a.bench_tie&&a.score[0]>a.score[1]);
    m.features.particles.pm25_fraction.valid=false;
    m.features.frame_ms=1000;run(true);assert(a.bench_tie);
    puts("PASS: fine particle support; withdrawal when unavailable");
    reset();sensor(CH_PM25,3,SAMPLE_VALID);sensor(CH_CO2_PPM,650,SAMPLE_VALID);
    sensor(CH_SHT_TEMP_C,28,SAMPLE_VALID);
    m.detector.decision.families=EVIDENCE_CARBON|EVIDENCE_HEAT;
    run(true);assert(a.leading==PHOENIX_CLASS_B&&a.bench_tie);
    sensor(CH_PM25,0,SAMPLE_MISSING);m.features.frame_ms=1000;run(true);
    assert(a.leading==PHOENIX_CLASS_A&&a.bench_tie);
    puts("PASS: low-PM B/K support withdrawn on PM loss");
    reset();sensor(CH_PM25,1100,SAMPLE_OVERRANGE);sensor(CH_CO_PPM,12,SAMPLE_VALID);
    sensor(CH_CO2_PPM,600,SAMPLE_VALID);
    m.detector.decision.families=EVIDENCE_PM|EVIDENCE_CARBON;
    m.features.co_co2_observed_ratio=(FeatureValue){0.03f,true,false};
    run(true);float prior_a=a.score[0];
    m.features.frame_ms=1000;m.features.co_co2_observed_ratio.value=0.001f;
    run(true);float smoothed_a=a.score[0];
    m.features.frame_ms=4000;run(true);float instant_a=a.score[0];
    assert(prior_a>smoothed_a && smoothed_a>instant_a);
    assert(fabsf(smoothed_a-(prior_a+instant_a)*0.5f)<0.001f);
    puts("PASS: consecutive score smoothing and gap reset");
}
