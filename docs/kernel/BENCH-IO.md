# Storage and memory: 4.19 against mainline 7.4

`tools/device/bench-io.sh` on santoni, 2026-12-24, both in RobustBoot from the same build, all cores at full speed, the middle of
three runs. Higher is better for MB/s, lower for ms. **Measured before 0.6**: since then the memory clock follows the need, and the
eMMC's processor is kept ready (docs/kernel/WORK-LIST.md, C16b, C21). Not measured again in RobustBoot.

| | 4.19 | 7.4 | |
|---|---|---|---|
| eMMC, read | 186 MB/s | 208 MB/s | +12 % |
| eMMC, read through ext4 | 182 MB/s | 193-203 MB/s | +6 to 12 % |
| eMMC, written through ext4 and synced | 75 MB/s | 83 MB/s | +11 % |
| SD card, read | 22 MB/s | 22 MB/s | the card is the limit |
| 1500 small files read | 460 ms | 420 ms | 9 % less |
| 1500 small files copied and deleted | 460 ms | 380 ms | 17 % less |
| 1500 small files made | 360 ms | 440 ms | 22 % more |
| a file already in memory, read | 1044 MB/s | 1422 MB/s | +36 % |
| a file copied in memory | 365 MB/s | 387 MB/s | +6 % |
| memory cleared for a program | 4357 MB/s | 3413 MB/s | -22 % |
| 300 programs started | 150 ms | 110 ms | 27 % less |
| gzip on all 8 cores | 23 MB/s | 19 MB/s, less each run | -17 %, warmer |
| memory left for use | 2398 MB | 2534 MB | +136 MB |

What helps on 7.4 and is on already: large folios in ext4, f2fs, exFAT and erofs (a file's pages handled in bigger pieces), the
multi-generational LRU (which pages to drop first), a smaller kernel.

What the measuring found, and what was done:
- **7.4 did not know its fast cores** (all counted as equal): a single busy task often ran on the 1.09 GHz cluster. Fixed in the
  device tree (kernel 7de206e44957): programs start 15 % sooner, memory is copied 6 % faster.
- **RobustBoot's checks were the slowest part, on both kernels**: busybox's SHA-256 at 35 MB/s and its `head -c` at 32 MB/s.
  With the CPU's SHA-256 instructions: 476-625 MB/s (core/rb-sha256).

Open:
- gzip on all cores slows down run by run on 7.4 only: it looks like the thermal limit (its first step is at 72 degrees), not
  proven. The memory clock was then always at its maximum, which adds heat.
- Small files are made 22 % slower: still open. Transparent huge pages always, madvise or never make no difference (430-500 ms),
  and the same files in tmpfs take 100 ms, so the time goes into ext4 or the eMMC. Memory is cleared 22 % slower: not looked into.

Why eMMC reads do not go beyond 208 MB/s: a direct read (no page cache, no file system) gives 208 as well, read-ahead from 128 KB
to 2 MB 207-208 (8 MB: 191), four readers at once 198. So the limit is below the file system: the chip, its bus or its driver.
Which of them is not known.
