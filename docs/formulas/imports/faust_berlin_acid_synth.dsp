import("stdfaust.lib");

declare name "Faust Berlin Acid Ladder";
declare author "Aethel Audio";
declare options "[midi:on][nvoices:8]";

// Idiomatic Faust poly synth with auto-mapped hslider UI controls
freq   = hslider("freq", 220, 40, 2000, 1);
gate   = button("gate");
cutoff = hslider("h:Filter/[0]cutoff[unit:Hz][scale:log]", 1100, 90, 9500, 1) : si.smoo;
res    = hslider("h:Filter/[1]res", 0.62, 0.05, 0.95, 0.01) : si.smoo;
sub    = hslider("h:Osc/[2]sub", 0.45, 0.0, 1.0, 0.01);
drive  = hslider("h:Drive/[3]drive", 0.42, 0.0, 1.0, 0.01);

env    = en.adsr(0.006, 0.22, 0.45, 0.28, gate);
osc    = (os.sawtooth(freq) + os.square(freq * 0.5) * sub) * 0.65;

process = osc
        : ve.moog_vcf(res, cutoff + env * 1400)
        : ef.cubicnl(drive, 0)
        : *(env);
