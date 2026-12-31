#ifndef CAIHONG_ADSP_TCS1_H
#define CAIHONG_ADSP_TCS1_H
#include <stdint.h>

namespace CaihongTcs1 {
// Registers below are relative to DRV2/TCS (board DT +0xd00). Only the
// existing ADSP slot 1 and its bit in the shared IRQ latch are supported.
constexpr uint32_t slot=672, cmdStride=24, irqBit=1u<<1;
constexpr uint32_t irqEnable=0x00, irqStatus=0x04, irqClear=0x08;
constexpr uint32_t waitCtl=slot+0x20, control=slot+0x24, status=slot+0x28, cmdEnable=slot+0x2c;
constexpr uint32_t msg0=slot+0x34, addr0=slot+0x38, val0=slot+0x3c, cmdStatus0=slot+0x40;
constexpr uint32_t amc=1u<<16, trigger=1u<<24, issued=1u<<8, complete=1u<<16;
constexpr uint32_t msg=8u|(1u<<8)|(1u<<16), both=3u;
constexpr unsigned readbackTries=16;
struct Request { uint32_t address[2]; uint32_t value[2];
#ifdef CAIHONG_WLAN_CATALOG
    bool readVrm{}, bbVoltage{}, bbEnable{};
#endif
 };
struct Ack { uint32_t slotStatus{}, cmd0{}, cmd1{};
#ifdef CAIHONG_WLAN_CATALOG
    uint32_t reply[2]{};
#endif
 };
enum class State : uint8_t { free, preparing, armed, readingAck, acked, quarantined, cleaning, draining };
enum class Result : uint8_t { complete, waiting, rejected, badReadback, badAck, timedOut, ambiguous };
struct Ticket { uint64_t generation{}; };
constexpr uint32_t liveDrvId=0x00030200;

constexpr bool checkCapacity(uint32_t id,uint32_t prnt) {
    const auto slots=(prnt>>12)&0x3f, per=(prnt>>27)&0x1f;
    return id==liveDrvId && slots>=8 && slots<=32 && per>=2 && per<=16;
}
constexpr bool commandOk(uint32_t x) {return (x&(issued|complete))==(issued|complete);}
constexpr bool resourceOk(uint32_t x) {return x && ((x>>16)&7)==3;}

constexpr uint32_t message(const Request &r) {
#ifdef CAIHONG_WLAN_CATALOG
    if(r.readVrm)return 0x108;
#else
    (void)r;
#endif
    return msg;
}
constexpr bool single(const Request &r){return message(r)==0x108;}
constexpr unsigned maskFor(const Request &r){return single(r)?1u:both;}
class FixedLane {
    alignas(8) uint64_t token_{};
    // Written only by the SPI5 ISR after claiming readingAck; released by
    // the ISR transition to acked and consumed only after an acquire load.
    Ack irqAck_{};
    static constexpr uint64_t pack(Ticket t,State s) {return (t.generation<<3)|static_cast<unsigned>(s);}
    static constexpr State phase(uint64_t u) {return static_cast<State>(u&7);}
    static constexpr Ticket generation(uint64_t u) {return {u>>3};}
    uint64_t get() const {return __atomic_load_n(&token_,__ATOMIC_ACQUIRE);}
    bool replace(uint64_t expected,uint64_t desired) {
        return __atomic_compare_exchange_n(&token_,&expected,desired,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool move(Ticket t,State a,State b) {return t.generation && replace(pack(t,a),pack(t,b));}
    void isolate(Ticket t) {
        for(unsigned n=0;n<4;++n) {
            const auto w=get();
            if (generation(w).generation!=t.generation || phase(w)==State::quarantined) return;
            if (replace(w,pack(t,State::quarantined))) return;
        }
        // The fixed worker is the only thread that can begin another transfer.
        // If IRQ state advanced repeatedly, still must never release this slot.
        const auto w=get();
        if (generation(w).generation==t.generation)
            __atomic_store_n(&token_,pack(t,State::quarantined),__ATOMIC_RELEASE);
    }
    template<class IO> static bool writeConfirmed(IO &io,uint32_t reg,uint32_t value) {
        io.write(reg,value);
        for (unsigned n=0;n<readbackTries;++n) {
            if (io.read(reg)==value) return true;
            io.pause();
        }
        return false;
    }
    template<class IO> static bool idle(IO &io) {return (io.read(status)&1u)!=0;}
    template<class IO> static bool clear(IO &io) {
        return idle(io)&&io.read(control)==0&&io.read(waitCtl)==0&&io.read(cmdEnable)==0&&!(io.read(irqStatus)&irqBit);
    }
    template<class IO> static bool fingerprint(IO &io,const Request &r) {
        if (io.read(waitCtl)!=maskFor(r) || io.read(cmdEnable)!=maskFor(r)) return false;
        for (unsigned i=0;i<(single(r)?1u:2u);++i) {
            const auto d=cmdStride*i;
            if(io.read(msg0+d)!=message(r) || io.read(addr0+d)!=r.address[i] || (!single(r) && io.read(val0+d)!=r.value[i])) return false;
        }
        return true;
    }
public:
    State state() const {return phase(get());}
    template<class IO> Result start(IO &io,const Request &r,Ticket &t) {
        t={};
#ifdef CAIHONG_WLAN_CATALOG
        if (r.bbEnable) {
            if(r.readVrm || r.bbVoltage || r.address[0]!=0x44104 || r.address[1]!=0x40304 ||
               r.value[0]>1 || r.value[0]!=r.value[1])return Result::rejected;
        } else if (r.bbVoltage) {
            if(r.readVrm || r.address[0]!=0x44100 || r.address[1]!=0x40300 ||
               !((r.value[0]==940 && r.value[1]==976) || (!r.value[0] && !r.value[1])))
                return Result::rejected;
        } else if (r.readVrm) {
            const auto base=r.address[0];
            if((base&0xffff0003u)!=0x40000 || (base&255)>8 || r.address[1] ||
               r.value[0] || r.value[1]) return Result::rejected;
        } else
#endif
        if (!resourceOk(r.address[0]) || !resourceOk(r.address[1]) || r.address[0]==r.address[1] ||
            r.value[0]>15 || r.value[1]>15) return Result::rejected;
        const auto before=get();
        if (phase(before)!=State::free || !clear(io)) return Result::rejected;
        const Ticket next{generation(before).generation+1};
        if (next.generation>=(uint64_t(1)<<61) || !replace(before,pack(next,State::preparing))) return Result::rejected;
        t=next;
        // Do not route any interrupt through the checked handler before an
        // idle, zero-enable, no-pending lane has been reserved.
        io.armRoute();
        const auto ien=io.read(irqEnable);
        // Same masked field as the original ADSP producer, no write when set.
        bool ok=(ien&irqBit) || writeConfirmed(io,irqEnable,ien|irqBit);
        for (unsigned i=0;ok&&i<(single(r)?1u:2u);++i) {
            const auto d=cmdStride*i;
            io.write(msg0+d,message(r));io.write(addr0+d,r.address[i]);if(!single(r))io.write(val0+d,r.value[i]);
        }
        ok=ok && writeConfirmed(io,waitCtl,maskFor(r)) && writeConfirmed(io,cmdEnable,maskFor(r)) &&
           writeConfirmed(io,control,amc) && fingerprint(io,r) && idle(io) && !(io.read(irqStatus)&irqBit);
        // No existing owner or pending bit at entry; publish only after the
        // final pending-bit check. The next hardware write is the actual trigger.
        if (!ok || !move(t,State::preparing,State::armed)) {isolate(t);return Result::badReadback;}
        io.write(control,amc|trigger);
        return Result::waiting;
    }

    template<class IO> bool interrupt(IO &io) {
        if (!(io.read(irqStatus)&irqBit)) return false;
        for (unsigned attempts=0;attempts<3;++attempts) {
            const auto w=get();
            const Ticket t=generation(w);
            const State was=phase(w);
            if (was==State::readingAck || was==State::draining) return true;
            const State claimed=was==State::armed?State::readingAck:State::draining;
            if (!replace(w,pack(t,claimed))) continue;
            // Read after obtaining sole W1C rights, not from an earlier
            // observation that could have been retired by another delivery.
            if (!(io.read(irqStatus)&irqBit)) {
                (void)replace(pack(t,claimed),w);
                return false;
            }
            if (claimed==State::readingAck)
                irqAck_={io.read(status),io.read(cmdStatus0),io.read(cmdStatus0+cmdStride)};
#ifdef CAIHONG_WLAN_CATALOG
            // RSC v3 CMD_RESP_DATA is sampled by the ISR before W1C.
            if(claimed==State::readingAck && io.read(msg0)==0x108)
                irqAck_.reply[0]=io.read(cmdStatus0+4);
#endif
            io.write(irqClear,irqBit);
            if (claimed==State::readingAck)
                (void)move(t,State::readingAck,State::acked);
            else
                (void)replace(pack(t,State::draining),pack(t,State::quarantined));
            return true;
        }
        return true;
    }

    template<class IO> Result collect(IO &io,Ticket t,const Request &request,Ack &reported) {
        if (!t.generation) return Result::rejected;
        const auto w=get();
        if (generation(w).generation!=t.generation || phase(w)==State::quarantined) return Result::ambiguous;
        if (phase(w)!=State::acked) return Result::waiting;
        reported=irqAck_;
        if (!commandOk(reported.cmd0)||(!single(request) && !commandOk(reported.cmd1)) || !fingerprint(io,request)) {
            isolate(t); return Result::badAck;
        }
        if (!idle(io)) return Result::waiting;
        if (!move(t,State::acked,State::cleaning)) return Result::ambiguous;
        const auto old=io.read(control);
        // Vendor order: drop TRIGGER, then AMC; verify each write. IRQ W1C
        // already happened exactly once in the ISR, never a second time here.
        bool ok=!(old&~(amc|trigger));
        if (ok && (old&trigger)) ok=state()==State::cleaning && writeConfirmed(io,control,old&~trigger);
        if (ok && (old&amc)) ok=state()==State::cleaning && writeConfirmed(io,control,0);
        ok=ok && state()==State::cleaning && writeConfirmed(io,cmdEnable,0) &&
           state()==State::cleaning && writeConfirmed(io,waitCtl,0) && clear(io);
        if (!ok || !move(t,State::cleaning,State::free)) {isolate(t);return Result::badReadback;}
        return Result::complete;
    }
    Result timeout(Ticket t) {
        if (!t.generation) return Result::rejected;
        isolate(t); return Result::timedOut;
    }
};
} // namespace CaihongTcs1
#endif
