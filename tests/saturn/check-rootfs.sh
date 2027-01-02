#!/bin/sh
# Run from the repository root after building both root filesystems.
set -eu
umask 022
images=${1:-bin/targets/cortina/saturn-glibc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

check_root() {
	local root="$1"
	# procd drops privileges before executing ubusd.
	grep -q '^ubus:x:81:81:' "$root/etc/passwd"
	for file in sbin sbin/ubusd sbin/saturn-slot; do
		[ "$(stat -c %a "$root/$file")" = 755 ] || {
			echo "$root/$file must have mode 0755" >&2
			exit 1
		}
	done
	for file in fw_printenv fw_setenv ubirmvol ubimkvol; do
		test -x "$root/usr/sbin/$file"
	done
	for file in base.zh-cn.lmo firewall.zh-cn.lmo footstrap.zh-cn.lmo gpon.zh-cn.lmo; do
		test -s "$root/usr/lib/lua/luci/i18n/$file"
	done
	for file in lib/preinit/79_saturn_overlay lib/upgrade/platform.sh sbin/saturn-slot; do
		cmp "target/linux/cortina/base-files/$file" "$root/$file"
	done
	python3 target/linux/cortina/scripts/patch-taroko-tls.py --check "$root"
	node tests/saturn/web.js "$root/www/luci-static/resources"
}

idx=0
for img in "$images"/*-erofs-rootfs.bin; do
	[ -f "$img" ] || continue
	idx=$((idx + 1))
	staging_dir/host/bin/fsck.erofs --extract="$tmp/ero-$idx" "$img"
	check_root "$tmp/ero-$idx"
done
for img in "$images"/*-squashfs-rootfs.bin; do
	[ -f "$img" ] || continue
	idx=$((idx + 1))
	unsquashfs -no-progress -d "$tmp/sq-$idx" "$img" \
		bin sbin lib usr etc www >/dev/null
	check_root "$tmp/sq-$idx"
done
[ "$idx" -gt 0 ] || { echo "No rootfs images found in $images" >&2; exit 1; }
echo "Saturn EROFS and SquashFS checks passed ($idx images)"
