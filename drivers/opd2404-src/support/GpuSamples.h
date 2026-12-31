#pragma once
struct CaiGpuSample {
    uint64_t stamp, pair;
    unsigned mode;
};
struct CaiGpuStats {
    uint64_t ticks=0,us=0,activeTicks=0,activeUs=0,clocks=0,busyTicks=0;
    unsigned peak=0,n=0;
    void add(CaiGpuSample a,CaiGpuSample b){
        if (!a.mode || a.mode!=b.mode || !a.stamp || b.stamp<=a.stamp) return;
        const uint64_t dt=b.stamp-a.stamp;
        if(dt<1000 || dt>40000) return;
        const uint64_t dc=uint32_t(b.pair-a.pair);
        const uint64_t db=uint32_t((b.pair>>32)-(a.pair>>32));
        if (!dc || dc>1000*dt || (a.mode==2 && db*10>dt*192+1920)) return;
        ticks+=dc; us+=dt; ++n;
        const unsigned mhz=unsigned((dc+dt/2)/dt);
        if (mhz>peak) peak=mhz;
        if (a.mode==2) {
            clocks+=dt*192;
            busyTicks+=db*10;
            if (db*1000>=dt*192*85) {activeUs+=dt; activeTicks+=dc;}
        }
    }
    unsigned avg() const {return us?unsigned((ticks+us/2)/us):0;}
    unsigned loaded() const {return activeUs?unsigned((activeTicks+activeUs/2)/activeUs):0;}
    unsigned busy() const {return clocks?unsigned((busyTicks*100+clocks/2)/clocks):101;}
};
