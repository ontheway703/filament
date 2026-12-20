# Synchronizing gltfio_ext

The reference is the upstream release **v1.82.0** at
`7784a775b8ccc6ef5c88570c405384dd13924970`. The preceding release was v1.75.0
at `0e58877c09afb1aacd09ff640f74d2adcd2a7e80`. Record both tag and resolved
commit after each validated sync.

## Establish the delta

Use a clean worktree on a separate sync branch. Record the fork commit and run
the [fixture suite](test/README.md) before porting. Compare upstream release
tags from the repository root. Set `NEXT` to the verified target tag.

```sh
git rev-parse "v1.82.0^{commit}" "${NEXT}^{commit}"
git diff --stat v1.82.0 "$NEXT" -- libs/gltfio filament/backend libs/filabridge
git diff --find-renames v1.82.0 "$NEXT" -- libs/gltfio
```

Check new source files, build flags, generated materials, platform limits and
public headers alongside implementation changes. Review the corresponding
extension functions individually. A directory copy or an automatic namespace
rewrite can remove behavior that has no upstream counterpart.

## Merge by responsibility

| Area | Preserve and test |
| --- | --- |
| Parsing and uploads | In `src/AssetLoader.cpp`, `src/ResourceLoader.cpp` and `src/extended/`, check used skin palettes against the configured limit. An unused oversized declaration and an oversized rendered palette have different outcomes. Check failed imports and release of temporary data. |
| Instance lifetime | Review `src/FilamentAsset.cpp`, `src/FilamentInstance.cpp` and the corresponding private headers together. Keep independent instance animation, initial transforms, morph weights and materials. Exercise instance creation before and after releasing source data. |
| Sampling | In `src/Animator.cpp`, compare embedded and external paths for single keys, STEP boundaries, nonuniform CUBICSPLINE intervals, rotations and partial clips. Check bone updates and bind pose restoration. |
| External sources | Keep `AnimationAsset` and `AnimationBinding` under `include/gltfio_ext/` and `src/`. Verify complete extraction before publishing a source. Inspect target ambiguity, duplicate channels, channel diagnostics and rejection of clips with no usable channels. |
| Animation cache | `CachedAnimation`, lookup indices, replacement and eviction live in `src/Animator.cpp`. Exercise source-qualified lookup, name collisions, capacity, LRU ordering and rollback. Material archive and Draco caches serve other purposes. |
| Interfaces | Compare `include/gltfio/` with `include/gltfio_ext/`. Verify callers, overloads and affected language bindings. Check the two namespaces can coexist. |

## Validate and recover

1. Build Debug and Release in separate output directories. Follow the
   [desktop test inventory](test/README.md) to build all test targets, then
   run `./libs/gltfio_ext/run_tests.sh` from the repository root. Investigate
   missing executables, skipped tests and changed counts.
2. From `out/cmake-debug/libs/gltfio_ext`, use
   `./test_animator_playback --gtest_filter='*Compatibility*'` to isolate
   indexed playback, internal versus external sampling and cross-fade.
   Run `./test_instance_lifecycle` for isolation, channel and palette cases.
3. Check real GPU output separately from NOOP tests. Pair the WebGL2 host tools
   and material archive with the same UBO configuration as the runtime.
   Test the configured joint boundary, one over it and an unused declaration.
   Rebuild affected mobile libraries and test their consumers.
4. Record toolchains, input hashes and results. If a regression appears, retain
   the failing branch, reproduce on the recorded baseline in a separate
   worktree, then revert the responsible change on the sync branch and rerun.
