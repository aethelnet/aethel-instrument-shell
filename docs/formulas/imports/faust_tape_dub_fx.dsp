import("stdfaust.lib");

declare name "Faust Dub Tape Feedback FX";
declare author "Aethel Audio";

// Parallel wet/dry + recursive feedback (~) + damped tape saturation
delay_ms = hslider("h:Tape/[0]delay_ms[unit:ms]", 165, 12, 300, 1) : si.smoo;
fb       = hslider("h:Tape/[1]feedback", 0.58, 0.05, 0.88, 0.01) : si.smoo;
damp     = hslider("h:Tape/[2]damp[unit:Hz]", 3400, 400, 10000, 10) : si.smoo;
drive    = hslider("h:Tape/[3]drive", 0.35, 0.0, 1.0, 0.01);
wet      = hslider("h:Mix/[4]mix", 0.55, 0.0, 1.0, 0.01);

d_samps  = ba.sec2samp(delay_ms * 0.001);
tape_dly = (+ : de.fdelay(48000, d_samps) : fi.lowpass(2, damp) : ef.cubicnl(drive, 0)) ~ *(fb);

process  = _ <: _, tape_dly : *(1 - wet), *(wet) :> fi.dcblocker;
