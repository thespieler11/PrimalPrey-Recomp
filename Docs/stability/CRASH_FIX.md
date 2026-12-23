# December crash fix · upper X clip pointer level

## Verified

**Root cause.** The crash is a pointer-level bug in the original game's horizontal edge clipper at 00528CB0 (RVA 00128CB0). No code ever stores 608 into a pointer field. The caller at 00529457 legitimately saves its triangle index (EDI = 608) on the stack directly after the last point-pointer slot. The clipper's upper X branch then reads the word **beside** a slot instead of the Y inside the pair that slot points to:

| Copy | Bytes | Reads | Should read |
| --- | --- | --- | --- |
| Lower clip, low endpoint Y (00528D14/21) | 8B 55 00 … 8B 52 04 | M(M(EBP) + 4) | correct |
| Lower clip, high endpoint Y (00528D3C/44) | 8B 11 … 8B 52 04 | M(M(ECX) + 4) | correct |
| **Upper clip, low endpoint Y (00528DC2/CA)** | 8B 55 04 … 8B 12 | **M(M(EBP + 4))** | M(M(EBP) + 4) |
| **Upper clip, high endpoint Y (00528DDC/DF)** | 8B 51 04, 8B 12 | **M(M(ECX + 4))** | M(M(ECX) + 4) |

In C this is the precedence slip *slot[1] for (*slot)[1]. The vertical clipper (00528FE0–00529180) uses M(M(s) + 4) everywhere. A byte scan of the whole executable finds these two sequences only once each.

**Trigger.** Any edge whose larger X is at least the clip limit (+4024) and whose smaller X is at most the limit. The bad reads run before the equality exit at 00528DF2, so X exactly equal to the limit is enough. On an edge whose neighbour word is another valid slot, the original silently copies a wrong Y (a shadow glitch, no crash). When the neighbour is the caller's saved EDI, it dereferences the face index. Decreasing order faults at 00528DCA (December). Increasing order faults at 00528DDF. Ordinary shadow projections stay inside the 2× buffer, which is why this branch is rare.

**Fix.** [fix_clip_upper.py](fix_clip_upper.py) rewrites both copies to M(M(slot) + 4) with equal-length code, rewriting 39 bytes at two sites inside the helper (14 bytes actually differ) and nothing else:

~~~text
00528DB0  mov edx,[ebp]        ; low slot -> pair
          xor ebx,ebx
          mov esi,00792D60
          mov edi,[edx]        ; X (EDI is reloaded at 00528DD4)
          mov [00792D60],edi
          mov edx,[edx+4]      ; Y from inside the pair
          mov ebp,00792D48
          mov [00792D64],edx
          nop ; nop
00528DDC  mov edx,[edx+4]      ; EDX still holds M(ECX) from 00528DD2
          xchg ax,ax
~~~

No flags or registers live past the block change meaning. The second site can no longer fault separately because it reads through the same pointer just dereferenced at 00528DD4, so no extra null guard is needed at 00528DDF.

**Emulated evidence** ([test_fix_clip_upper.py](test_fix_clip_upper.py), Unicorn, no game execution) runs the real helper bytes from build 1.0.0.1 against the December stack layout:

- Original bytes with the December points (7F36A300,4074B700), (80222100,4224AB00), limit 127 and saved EDI 0x260 beside the slots fault on a read at **EIP 00528DCA**, matching the dump.
- The lower clip in emulation produces (0, C1A00E99) at the low slot, matching the published dump scratch at 00792D68.
- Reversed order faults at **00528DDF** on the original and with only the first site fixed.
- Fixed bytes match an independent reference clipper on the December edge and 1,500 random edges, including full-range 32-bit coordinates and limits 15–255.
- Without an upper clip the original and the reference agree on every sampled edge, so the fix leaves the untouched paths alone.

## Not verified

- No game launch with the fixed executable. The game's fullscreen DirectDraw window would take focus, so no live run was made.
- The limit 127 for December is the reconstructed 2× value, not read from the dump heap.
- Why face 608's corners were projected to such extreme values (H1/H2 in [DECEMBER_CAUSE.md](DECEMBER_CAUSE.md)) is still open. The fix removes the crash for any such input, but shadows from a bad projection could still look wrong.

## Assumptions

- The helper is entered only from the polygon builder at 00528E70 with ECX = the clip object, as all three reviewed gathers do.
- Unicorn models the 32-bit integer and memory behaviour of these instructions faithfully.

## Apply · lead only, after Clint approves

python -B Docs/stability/fix_clip_upper.py --out <new folder>\PrimalPrey.exe writes a patched copy and refuses the installed game folder, the source folder, an existing file or any build other than SHA-256 4FE6AEB8…6278. Patched SHA-256: AEF6278B1CE0E8FB08B99CC3AA17FA5206BBABFBDA15A09B07A6AD13A16346DC. Use it only in a disposable Play-Test copy. Roll back by using the original executable.
