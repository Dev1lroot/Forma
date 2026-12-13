#!/usr/bin/env bash
# The standard materials Forma ships (assets/materials/*.materia), made from ambientCG's material packs
# (ambientcg.com, CC0: public domain) by Forma itself: `forma --materia-from-images`.
#
#   tools/make-materials.sh [forma] [folder]
#
# folder (default assets/materials) holds the packs as downloaded (Name_1K-JPG.zip); each becomes Name.materia there,
# with its base colour, normal (OpenGL's), roughness, metalness, ambient occlusion, height and opacity pictures, a tile
# of so many metres by its kind, re-encoded smaller (ImageMagick). The packs themselves are not kept in the repository (.gitignore).
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
forma="${1:-$here/build/forma}"
dir="${2:-$here/assets/materials}"
[ -x "$forma" ] || { echo "no forma at $forma (build it first)" >&2; exit 1; }
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# metres one tile covers, by the pack's kind (the word its name starts with)
tile_of() {
  case "$1" in
    Ground*|Rock*|PavingStones*|Planks*) echo 2 ;;
    Bricks*|Plaster*|RoofingTiles*|Wood*) echo 1.5 ;;
    *) echo 1 ;;
  esac
}
# "PavingStones126A" -> "Paving Stones 126A"
pretty() { echo "$1" | sed -E 's/([a-z])([A-Z])/\1 \2/g; s/([A-Za-z])([0-9])/\1 \2/'; }

made=0
for zip in "$dir"/*_1K-JPG.zip; do
  [ -e "$zip" ] || continue
  base="$(basename "$zip" _1K-JPG.zip)"
  [[ "$base" =~ ^[A-Za-z]+[0-9]+[A-Z]?$ ]] || { echo "skipped: $(basename "$zip") (not an ambientCG pack)"; continue; }
  out="$tmp/$base"
  mkdir -p "$out"
  unzip -q -o "$zip" '*_Color.jpg' '*_NormalGL.jpg' '*_Roughness.jpg' '*_Metalness.jpg' '*_AmbientOcclusion.jpg' \
    '*_Displacement.jpg' '*_Opacity.jpg' -d "$out" 2>/dev/null || true
  # (re-encoded: the packs' JPEGs are near lossless, several MB at 1K; normal maps a little finer, they show it most)
  for f in "$out"/*.jpg; do
    [ -e "$f" ] || continue
    case "$f" in *_NormalGL.jpg) q=90 ;; *) q=85 ;; esac
    magick "$f" -strip -quality "$q" "$f" 2>/dev/null || convert "$f" -strip -quality "$q" "$f"
  done
  mapfile -t pics < <(find "$out" -name '*.jpg' | sort)
  [ "${#pics[@]}" -gt 0 ] || { echo "skipped: $base (no pictures)"; continue; }
  "$forma" --materia-from-images "$dir/$(pretty "$base" | tr ' ' '_').materia" --name "$(pretty "$base")" \
    --tile "$(tile_of "$base")" "${pics[@]}"
  made=$((made + 1))
done
echo "$made materials in $dir"
