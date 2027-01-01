# Native Win32 vs compact Direct3D (before Windows history integration)

[Measured results](results/native-results.csv) from five alternating pairs of release builds, with 129,120–129,121 indexed entries, 300 queries per process and 847 icon paths. The baseline uses the previously optimized GPU renderer. Memory was sampled with the launcher visible, before any working-set trimming.

| Metric | Compact GPU | Native Win32 |
| --- | ---: | ---: |
| Startup private working set after indexing | 44.43 MiB | 6.12 MiB |
| Startup private commit after indexing | 77.54 MiB | 8.27 MiB |
| Startup total working set after indexing | 76.05 MiB | 20.07 MiB |
| Private commit after 300 queries | 84.21 MiB | 12.03 MiB |
| First UI turn | 101 ms | 46 ms |
| Index ready | 425 ms | 445 ms |
| Mean query update | 3.68 ms | 2.79 ms |
| Mean update including icon preparation | 10.14 ms | 8.69 ms |
| Process CPU time per run | 3.94 s | 3.86 s |

Private working set counts resident pages unique to the process. Total working set includes shared pages, and exceeds 15 MiB on this system. Private commit can include pages outside RAM. These indexed startup values exclude temporary peaks during indexing. The launcher still asks Windows to trim resident pages on hide.

Values are medians across five processes except query means, which cover 1,500 queries per renderer. Each process repeats a sequence of decimal strings from 100 through 249 twice, replacing every fifth query with `doc`. Both paths use the same Blood state update, ranking, native file index and icon cache. Startup timing begins at application entry. The first UI turn measures completion of the initial draw request. The query benchmark excludes physical keyboard delivery and frame presentation. The GPU runner and native message loop schedule frames differently. Median index readiness increased 20 ms, while the mean decreased from 474 to 463 ms.

The Win32 edit control uses Windows caret, selection and text rendering conventions. GDI rounded rectangles, typography and antialiasing can differ slightly from the GPU version. The old GPU layout and theme are retained under `gpu/`. The native renderer uses a 128-slot icon cache and redraws on input, visibility, theme and DPI changes.

## Reproduce the comparison

Run in PowerShell 7 from the repository root with other launcher instances closed. The optional GPU scripts use the Blood 0.0.28 packages pinned in `gpu/package.lock` and the default Windows package cache. On a fresh machine, build the stock GPU benchmark first to populate the cache. The benchmark launches self-closing windows and reads the current profile index. The CSV files contain measurements and counts only.

```powershell
./benchmarks/benchmark.ps1 stock
./benchmarks/benchmark.ps1 small -Compact
./benchmarks/benchmark.ps1 native -Native
./benchmarks/compare.ps1 -Native -Rounds 5
```

The paired results are in `build/native-comparison.csv`. Individual runs overwrite `build/bench-<label>/samples.csv` and `startup.csv`. To build the optional GPU executable, run `./tools/build-compact.ps1`. The default Win32 build uses the [root build commands](../README.md#build--run).
