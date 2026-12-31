#pragma once
constexpr bool caiWlanReady(unsigned usb,unsigned touch,int error,unsigned irq,unsigned nextIrq,
                            unsigned frames,unsigned nextFrames){
    return usb==12 && touch==4 && !error && irq && nextIrq>irq && frames && nextFrames>frames;
}
