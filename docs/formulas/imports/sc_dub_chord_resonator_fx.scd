// SuperCollider Dub Chord Resonator & Space FX SynthDef
SynthDef(\dubSpaceResonator, { |cutoff = 1400, rq = 0.25, delay_s = 0.14, drive = 2.2|
    var inp, filt, echo, diff, out;
    inp  = SoundIn.ar(0);
    filt = BPF.ar((inp * drive).tanh, cutoff, rq);
    echo = CombL.ar(filt, 0.5, delay_s, 1.8);
    diff = AllpassL.ar(echo, 0.1, 0.031, 0.6);
    out  = LeakDC.ar((inp * 0.55) + (diff * 0.65)).softclip;
    Out.ar(0, out);
}).add;
