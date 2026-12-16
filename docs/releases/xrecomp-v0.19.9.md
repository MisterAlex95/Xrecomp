# XRecomp 0.19.9

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

One change from a report sent from the app (XRECOMP-15: an Xbox 360 game that did not boot).

- **Resume no longer brings back a black start (Xbox 360)**: leaving an Xbox 360 game before it had shown its first
  picture saved that point anyway, and every Resume started black again, even after an update or a new Prepare that
  could let it boot. The automatic slot is now written only once the game has shown a frame. A resumed point that
  never showed one is dropped, so the next start boots the game afresh. This is the rule the GameCube got in 0.19.6.

Known: Xbox 360 support is early. Only a few retail titles have been brought up (Warhammer: Battle March, Adventure
Time), and large titles may not start yet: a game that stays black will still stay black, though no longer because of
its saved point. Tested on our own test programs, not on a device.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### x360_resume test

- no _GNU_SOURCE redefinition warning (781cbf2e)

### Xbox 360

- no automatic slot before the first swapped frame (dca91259)

<!-- release:changes end -->
