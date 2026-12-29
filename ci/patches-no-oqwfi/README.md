# Thor patches without 0004 (a test driver)

The same Mesa commit and patches as `ci/patches` except
`0004-tu-occlusion-query-end-one-wfi-per-sysmem-pass.patch`: every occlusion query end keeps
Turnip's own wait for idle, as in Asterwake's Thor driver. It exists to tell whether that
patch is why the GPU culling (`DM_VK_RC_GPU=1`) loses the device on the AYN Thor Max while
Asterwake runs it there (dm/games/0400486024DEC000/README.md, build 550). Built by
thor-build.yml with `thor_patches=patches-no-oqwfi`; the driver's name ends in
"no query-end patch" so it installs beside the bundled one.
