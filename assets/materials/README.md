# Forma's standard materials

These materials ship with Forma and show in the Materials library. Each `.materia` holds a base colour and its PBR
maps (normal, roughness, and where the pack has them metalness, ambient occlusion, height and opacity) at 1K.

They are made from the material packs of [ambientCG](https://ambientcg.com) (Lennart Demes and contributors), which
are released under [Creative Commons CC0 1.0](https://docs.ambientcg.com/license/): public domain, free for any use
with no attribution required. We credit them anyway, with thanks. Each material keeps its ambientCG name (Bricks 038
is ambientCG's Bricks038), so its source can be found at `https://ambientcg.com/view?id=Bricks038`.

To make them again, or add more, put the packs as downloaded (`Name_1K-JPG.zip`) in this folder and run
`tools/make-materials.sh` (it uses Forma's `--materia-from-images` and ImageMagick). The packs themselves are not
kept in the repository.
