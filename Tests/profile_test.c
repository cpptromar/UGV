#include "field_policy.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static PhoenixMonitor m;
static FieldStartup start;
static FieldAdvisory a;
static void delta(PhoenixChannel ch,float raw,float change,SampleQuality q) {
    ChannelFeatures *c=&m.features.channel[ch];
    c->quality=q; c->raw=(FeatureValue){raw,sample_usable(q),q==SAMPLE_DEGRADED};
    c->reference[REF_EVENT].raw_delta=(FeatureValue){change,sample_usable(q),q==SAMPLE_DEGRADED};
}
static void reset(void) {
    memset(&m,0,sizeof m);field_advisory_init(&a);field_startup_init(&start,false);
    m.detector.decision.state=DETECTOR_FIRE_EVIDENCE;
}
static void score(const char *name) {
    field_advisory_step(&a,&m,&start,true,false);
    float sum=a.no_fire_score,best=a.no_fire_score;
    for(unsigned i=0;i<CLASS_COUNT;i++) {
        assert(isfinite(a.score[i])&&a.score[i]>=0.0f);sum+=a.score[i];best=fmaxf(best,a.score[i]);
    }
    assert(fabsf(sum-100)<0.001f);
    float winner=a.leading==PHOENIX_CLEAR?a.no_fire_score:a.score[a.leading-PHOENIX_CLASS_A];
    assert(fabsf(best-winner)<0.001f);
    printf("%s: N %.2f A %.2f B %.2f C %.2f D %.2f K %.2f GPIO %u\n",name,a.no_fire_score,a.score[0],a.score[1],a.score[2],a.score[3],a.score[4],(unsigned)a.leading);
}
int main(void) {
    reset();m.detector.decision.families=EVIDENCE_PM|EVIDENCE_CARBON;
    delta(CH_CO_PPM,29,20,SAMPLE_VALID);delta(CH_CO2_PPM,1000,500,SAMPLE_VALID);
    delta(CH_PM25,500,497,SAMPLE_VALID);delta(CH_SHT_TEMP_C,28,5,SAMPLE_VALID);
    m.features.co_co2_observed_ratio=(FeatureValue){0.04f,true,false};
    m.features.gas_ratio_mature=true;score("A-like synthetic");assert(a.leading==PHOENIX_CLASS_A);
    reset();m.detector.decision.families=EVIDENCE_CARBON|EVIDENCE_HEAT;
    delta(CH_CO_PPM,10,1,SAMPLE_VALID);delta(CH_CO2_PPM,1000,500,SAMPLE_VALID);
    delta(CH_PM25,4,1,SAMPLE_VALID);delta(CH_SHT_TEMP_C,28,5,SAMPLE_VALID);
    m.features.co_co2_observed_ratio=(FeatureValue){0.002f,true,false};
    m.features.gas_ratio_mature=true;score("B-like synthetic");assert(a.leading==PHOENIX_CLASS_B);
    reset();m.detector.decision.families=EVIDENCE_PM|EVIDENCE_HEAT;
    delta(CH_CO_PPM,9,0,SAMPLE_VALID);delta(CH_CO2_PPM,510,10,SAMPLE_VALID);
    delta(CH_PM25,200,197,SAMPLE_VALID);delta(CH_SHT_TEMP_C,38,15,SAMPLE_VALID);
    score("Low-carbon thermal aerosol (ambiguous)");assert(a.score[3]>a.score[2]);
    delta(CH_PM25,1200,1197,SAMPLE_OVERRANGE);m.features.frame_ms=1000;
    score("Saturated PM, numerical profile withdrawn");assert(a.bench_tie);
    reset();m.detector.decision.families=EVIDENCE_PM|EVIDENCE_REACTIVE;
    delta(CH_VOC_RAW,27000,-1000,SAMPLE_VALID);
    delta(CH_PM25,200,197,SAMPLE_VALID);delta(CH_CO2_PPM,700,200,SAMPLE_VALID);
    delta(CH_CO_PPM,9,0,SAMPLE_VALID);delta(CH_SHT_TEMP_C,26,3,SAMPLE_VALID);
    score("Oil/aerosol-like overlapping profile");assert(a.score[4]>a.score[2]);
    m.features.channel[CH_PM25].reference[REF_EVENT].raw_delta.valid=false;
    m.features.frame_ms=1000;score("Missing PM reference, profile withdrawn");assert(a.bench_tie);
    puts("PASS: bounded provisional profiles, normalized argmax, missing reference and saturation fallback");
}
