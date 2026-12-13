# tools/lib/device.sh: the device-profile API every RobustBoot host tool uses. Source it, then call
#   rb_load_device <vendor/codename>        load devices/<id>/device.env (+ partitions.conf), validate it
#   rb_need <KEY>...                        fail unless these profile keys are set (feature-specific keys)
#   rb_parts <class>                        names in a partitions.conf class (protected, identity, ...)
#   rb_in_class <class> <name>              true if <name> is in <class>
#   rb_linked_sets                          one linked set per line
#   rb_verify_phone <adb args...>           refuse unless the connected phone matches DEVICE_MATCH and the GPT
# Bash 3.2 compatible (macOS).

RB_ROOT=${RB_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}

# Keys every device must define; feature keys (KERNEL_*, TWRP_*) are checked by the tool that needs them
RB_REQUIRED_KEYS="RB_DEVICE_ID DEVICE_NAME DEVICE_CODENAME DEVICE_MATCH DEVICE_REQUIRED_PARTS DISK BYNAME SECTOR_SIZE
BOOT_AB BOOT_HEADER_VERSION BOOT_KERNEL_FORMAT FASTBOOT_BOOT_WORKS ARCH RB_TOOLS_ARCH RB_TOOLS_MARCH
DISPLAY_BACKEND DISPLAY_DEVICE"

rb_die(){ echo "robustboot: $*" >&2; exit 1; }

rb_load_device(){
  local id=${1:?device id <vendor>/<codename> (see devices/)}
  case $id in */*) ;; *) rb_die "device id must be <vendor>/<codename>, got '$id'";; esac
  case $id in *..*|/*) rb_die "bad device id '$id'";; esac
  DEVICE_DIR=$RB_ROOT/devices/$id
  [ -f "$DEVICE_DIR/device.env" ] || rb_die "no profile $DEVICE_DIR/device.env (available: $(rb_list_devices | tr '\n' ' '))"
  # The profile is data: plain assignments only, no command substitution
  if grep -nE '\$\(|`' "$DEVICE_DIR/device.env" >&2; then rb_die "$id/device.env must not run commands"; fi
  set -a; . "$DEVICE_DIR/device.env"; set +a
  [ "$RB_DEVICE_ID" = "$id" ] || rb_die "$id/device.env says RB_DEVICE_ID=$RB_DEVICE_ID"
  rb_need $RB_REQUIRED_KEYS
  [ -f "$DEVICE_DIR/partitions.conf" ] || rb_die "$id has no partitions.conf"
  export DEVICE_DIR
}

rb_need(){
  local k missing=
  for k in "$@"; do eval "[ -n \"\${$k:-}\" ]" || missing="$missing $k"; done
  [ -z "$missing" ] || rb_die "${RB_DEVICE_ID:-device} profile is missing:$missing"
}

rb_list_devices(){ (cd "$RB_ROOT/devices" && ls -d */*/ 2>/dev/null | sed 's#/$##' | grep -v '^_'); }

rb_parts(){ awk -v c="$1" '$1==c{for(i=2;i<=NF;i++)print $i}' "$DEVICE_DIR/partitions.conf"; }

rb_in_class(){ rb_parts "$1" | grep -qx "$2"; }

rb_linked_sets(){ awk '$1=="linked"{$1="";sub(/^ /,"");print}' "$DEVICE_DIR/partitions.conf"; }

# Usage: rb_verify_phone adb -s SERIAL
rb_verify_phone(){
  local props p ok= missing= parts
  props=$("$@" shell -n 'getprop ro.product.device; getprop ro.build.product; getprop ro.product.vendor.device' </dev/null | tr -d '\r')
  for p in $props; do case " $DEVICE_MATCH " in *" $p "*) ok=$p;; esac; done
  [ -n "$ok" ] || rb_die "connected phone reports '$(echo $props)', which is not $RB_DEVICE_ID ($DEVICE_MATCH). Wrong device profile?"
  parts=" $("$@" shell -n "ls $BYNAME" </dev/null | tr -d '\r' | tr '\n' ' ') "
  for p in $DEVICE_REQUIRED_PARTS; do case $parts in *" $p "*) ;; *) missing="$missing $p";; esac; done
  [ -z "$missing" ] || rb_die "phone matches '$ok' but lacks partitions:$missing. Refusing."
  echo "robustboot: phone verified as $RB_DEVICE_ID ($ok)" >&2
}
