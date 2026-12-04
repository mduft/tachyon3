#!/usr/bin/env bash
set -eu

nm=$1
image=$2
symbols=$("$nm" -P -S --defined-only "$image")
declare -A address size
while read -r name type value length; do
    address["$name"]=$value
    size["$name"]=${length:-0}
done <<< "$symbols"

required=(_core_vma_start _core_lma_start _core_vma_bss _core_vma_ebss _core_lma_ebss
          layout_bss layout_bss_subsection layout_lbss layout_lbss_subsection)
for name in "${required[@]}"; do
    if [[ ! ${address[$name]:-} =~ ^[[:xdigit:]]+$ ]] ||
       [[ ! ${size[$name]:-} =~ ^[[:xdigit:]]+$ ]]; then
        echo "Missing or invalid layout symbol: $name" >&2
        exit 1
    fi
done

vma_offset=$((16#${address[_core_vma_start]} - 16#${address[_core_lma_start]}))
bss_start=$((16#${address[_core_vma_bss]}))
bss_end=$((16#${address[_core_vma_ebss]}))
physical_end=$((16#${address[_core_lma_ebss]}))

for name in layout_bss layout_bss_subsection layout_lbss layout_lbss_subsection; do
    start=$((16#${address[$name]}))
    length=$((16#${size[$name]}))
    if (( length == 0 || start < bss_start || start > bss_end - length ||
          start - vma_offset + length > physical_end )); then
        echo "$name lies outside the zeroed or reserved BSS range" >&2
        exit 1
    fi
done

echo "Kernel linker layout tests passed"
