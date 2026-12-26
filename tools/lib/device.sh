# tools/lib/device.sh: the device-profile API every RobustBoot host tool uses. Source it, then call
#   rb_load_device <vendor/codename>        load the device's family (families/<RB_FAMILY>/family.env), then
#                                           devices/<id>/device.env over it (the device wins), and validate
#   rb_file <path>                          the device's own <path> (under devices/<id>/), else its family's
#   rb_flat_env                             the merged profile as KEY=value lines, one per key (what the image
#                                           carries as /rb/device.env)
#   rb_need <KEY>...                        fail unless these profile keys are set (feature-specific keys)
#   rb_parts <class>                        names in a partitions.conf class (protected, identity, ...)
#   rb_in_class <class> <name>              true if <name> is in <class>
#   rb_linked_sets                          one linked set per line
#   rb_verify_phone <adb args...>           refuse unless the connected phone matches DEVICE_MATCH and the GPT
# Bash 3.2 compatible (macOS).

RB_ROOT=${RB_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}

# Keys every device must define (itself or through its family); feature keys (KERNEL_*) are checked by the tool that
# needs them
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
  # Profiles are data: plain assignments only, no command substitution
  if grep -nE '\$\(|`' "$DEVICE_DIR/device.env" >&2; then rb_die "$id/device.env must not run commands"; fi
  # Loading another device: none of the previous one's values may stay (a key only it sets would leak into this one)
  local k; for k in ${RB_LOADED_KEYS:-}; do unset "$k"; done
  local fam; fam=$(sed -n 's/^RB_FAMILY=//p' "$DEVICE_DIR/device.env" | tr -d '"')
  FAMILY_DIR=""
  if [ -n "$fam" ]; then
    case $fam in */*) ;; *) rb_die "$id: RB_FAMILY must be <vendor>/<family>, got '$fam'";; esac
    FAMILY_DIR=$RB_ROOT/families/$fam
    [ -f "$FAMILY_DIR/family.env" ] || rb_die "$id: no family profile $FAMILY_DIR/family.env"
    if grep -nE '\$\(|`' "$FAMILY_DIR/family.env" >&2; then rb_die "$fam/family.env must not run commands"; fi
    set -a; . "$FAMILY_DIR/family.env"; set +a
    [ "$RB_FAMILY_ID" = "$fam" ] || rb_die "$fam/family.env says RB_FAMILY_ID=$RB_FAMILY_ID"
  fi
  set -a; . "$DEVICE_DIR/device.env"; set +a
  [ "$RB_DEVICE_ID" = "$id" ] || rb_die "$id/device.env says RB_DEVICE_ID=$RB_DEVICE_ID"
  rb_need $RB_REQUIRED_KEYS
  [ -n "$(rb_file partitions.conf)" ] || rb_die "$id has no partitions.conf (nor its family)"
  RB_LOADED_KEYS=$( { [ -n "$FAMILY_DIR" ] && cat "$FAMILY_DIR/family.env"; cat "$DEVICE_DIR/device.env"; } |
                   sed -n 's/^\([A-Z][A-Z0-9_]*\)=.*/\1/p' | sort -u | tr '\n' ' ')
  export DEVICE_DIR FAMILY_DIR RB_LOADED_KEYS
}

rb_file(){
  if [ -e "$DEVICE_DIR/$1" ]; then echo "$DEVICE_DIR/$1"
  elif [ -n "${FAMILY_DIR:-}" ] && [ -e "$FAMILY_DIR/$1" ]; then echo "$FAMILY_DIR/$1"; fi
}

# The keys of the family file and the device file, each with its final value: one line per key, values with spaces
# quoted, newlines inside a value made spaces (the phone's scripts read it with sed)
rb_flat_env(){
  local k v keys
  keys=$( { [ -n "${FAMILY_DIR:-}" ] && cat "$FAMILY_DIR/family.env"; cat "$DEVICE_DIR/device.env"; } |
          sed -n 's/^\([A-Z][A-Z0-9_]*\)=.*/\1/p' | awk '!seen[$0]++')
  echo "# RobustBoot profile of $RB_DEVICE_ID${FAMILY_DIR:+ (family ${RB_FAMILY:-})}, merged by tools/lib/device.sh"
  for k in $keys; do
    eval "v=\${$k:-}"
    v=$(printf '%s' "$v" | tr '\n' ' ' | tr -s ' ' | sed 's/^ //; s/ $//')
    case $v in *" "*|"") echo "$k=\"$v\"" ;; *) echo "$k=$v" ;; esac
  done
}

rb_need(){
  local k missing=
  for k in "$@"; do eval "[ -n \"\${$k:-}\" ]" || missing="$missing $k"; done
  [ -z "$missing" ] || rb_die "${RB_DEVICE_ID:-device} profile is missing:$missing"
}

rb_list_devices(){ (cd "$RB_ROOT/devices" && ls -d */*/ 2>/dev/null | sed 's#/$##' | grep -v '^_'); }

rb_parts(){ awk -v c="$1" '$1==c{for(i=2;i<=NF;i++)print $i}' "$(rb_file partitions.conf)"; }

rb_in_class(){ rb_parts "$1" | grep -qx "$2"; }

rb_linked_sets(){ awk '$1=="linked"{$1="";sub(/^ /,"");print}' "$(rb_file partitions.conf)"; }

# Usage: rb_verify_phone adb -s SERIAL
rb_verify_phone(){
  local props p ok= missing= parts
  props=$("$@" shell -n 'getprop ro.product.device; getprop ro.build.product; getprop ro.product.vendor.device' </dev/null | tr -d '\r')
  for p in $props; do case " $DEVICE_MATCH " in *" $p "*) ok=$p;; esac; done
  [ -n "$ok" ] || rb_die "connected phone reports '$(echo $props)', which is not $RB_DEVICE_ID ($DEVICE_MATCH). Wrong device profile?"
  parts=" $("$@" shell -n "ls $BYNAME" </dev/null | tr -d '\r' | tr '\n' ' ') "
  for p in $DEVICE_REQUIRED_PARTS; do case $parts in *" $p "*) ;; *) missing="$missing $p";; esac; done
  [ -z "$missing" ] || rb_die "phone matches '$ok' but lacks partitions:$missing. Refusing."
  # one family shares product names (a unified ROM): the device tree tells its members apart
  if [ -n "${DEVICE_DT_COMPATIBLE:-}" ]; then
    "$@" shell -n "tr '\\000' '\\n' < /proc/device-tree/compatible" </dev/null | tr -d '\r' | grep -qxF "$(echo "$DEVICE_DT_COMPATIBLE" | tr ' ' '\n')" ||
      rb_die "phone matches '$ok' but its device tree is not $DEVICE_DT_COMPATIBLE: another phone of the family. Refusing."
  fi
  echo "robustboot: phone verified as $RB_DEVICE_ID ($ok)" >&2
}
