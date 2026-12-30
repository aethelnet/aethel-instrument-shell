<CsoundSynthesizer>
<CsInstruments>
sr = 48000
ksmps = 32
nchnls = 2
0dbfs = 1

instr MoogBrass
  kcps   cpsmidi
  kcut   chnget "cutoff"
  kres   chnget "res"
  kdrv   chnget "drive"
  kenv   madsr 0.015, 0.25, 0.65, 0.3
  asaw   vco2 0.7, kcps, 0
  aflt   moogladder asaw, kcut, kres
  asat   distort1 aflt, kdrv, 0.5, 0, 0
  aout   = asat * kenv
  outs   aout, aout
endin
</CsInstruments>
</CsoundSynthesizer>
