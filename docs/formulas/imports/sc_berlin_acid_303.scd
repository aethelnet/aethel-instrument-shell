// Classic SuperCollider Berlin 303 Acid SynthDef
SynthDef(\berlinAcid303, { |freq = 110, cutoff = 850, res = 2.4, drive = 2.8, sub = 0.45|
    var sig, flt, sat, env;
    env = EnvGen.kr(Env.perc(0.005, 0.35), doneAction: 2);
    sig = Saw.ar(freq) + (Pulse.ar(freq * 0.5, 0.5) * sub);
    flt = MoogFF.ar(sig, cutoff * (0.4 + (2.2 * env)), res);
    sat = (flt * drive).tanh;
    Out.ar(0, sat * env);
}).add;
