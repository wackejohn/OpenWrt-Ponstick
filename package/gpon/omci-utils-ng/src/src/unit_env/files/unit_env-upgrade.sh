# SPDX-License-Identifier: GPL-2.0-only

unit_env_backup_hook() {
	/usr/sbin/omng unit_env snapshot --quiet >/dev/null 2>&1
	return 0
}

case " $sysupgrade_init_conffiles " in
	*" unit_env_backup_hook "*) ;;
	*) sysupgrade_init_conffiles="unit_env_backup_hook $sysupgrade_init_conffiles" ;;
esac

# An owner's own MIB templates (gpon.onu.mib_file names a file of /etc/mibs) go into the archive too: every file there that the
# image did not ship, and the one the setting names, whoever made it: the next release may ship none. While a trial of the agent
# changes that setting, the one it goes back to as well. This hook goes LAST: sysupgrade's own writes the list anew.
own_mibs_backup_hook() {
	local f named
	named=" $(uci -q get gpon.onu.mib_file) $(jsonfilter -q -i /etc/omci-ng/agent/open.json \
		-e '@.changes[@.target="uci:gpon.onu.mib_file"].old' 2>/dev/null) "
	for f in /etc/mibs/*; do
		[ -f "$f" ] || continue
		case "$named" in *" ${f##*/} "*) ;; *) [ ! -e "/rom$f" ] || continue ;; esac
		grep -qxF "$f" "$1" || echo "$f" >> "$1"
	done
	return 0
}

case " $sysupgrade_init_conffiles " in
	*" own_mibs_backup_hook "*) ;;
	*) sysupgrade_init_conffiles="$sysupgrade_init_conffiles own_mibs_backup_hook" ;;
esac
