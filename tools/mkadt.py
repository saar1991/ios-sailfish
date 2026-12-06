#!/usr/bin/env python3
"""Build the minimal Apple Device Tree that the SWEET xnu needs to boot.

Only what the early boot path actually reads (see NOTES.md); every MMIO
address comes from the sweet live FDT. Usage:  mkadt.py OUT.adt [--dump] [--qemu] [--highmem] [--pixel1] [--wp210 [--bigfirst]]
--pixel1: Google Pixel 1 (sailfish, MSM8996) presented as an iPhone 8 instead.
--wp210:  Oukitel WP210 Pro (MT6895 / Dimensity 8200) presented as an iPhone 8.
"""
import hashlib, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adt  # noqa: E402

# Kernel-managed RAM: above every Qualcomm XPU carve-out (see NOTES.md)
PHYS_BASE = 0xb0000000
MEM_SIZE = 0x4d000000
# --highmem (phone only): the whole upper DDR bank. The live FDT memory node is
# <0x80000000 2G>, <0x1_00000000 0xfcc00000>; every fixed reserved-memory
# carve-out is in the low bank and the dynamic pools are limited below 4G.
HIGH_PHYS_BASE = 0x100000000
HIGH_MEM_SIZE = 0xfcc00000
# /arm-io children are relative to this; it must not be 0 (serial_init bails)
SOC_BASE = 0x01000000

GICD, GICD_SIZE = 0x17a00000, 0x10000
GICR, GICR_SIZE = 0x17a60000, 0x100000
FB, FB_SIZE = 0x9c000000, 0x1700000
SWEET_ECID = 0x5357454554000001  # 'SWEET' + 1, synthetic
FB_W, FB_H, FB_STRIDE = 1080, 2400, 1080 * 4
# Internal UFS host (ufshc@1d84000 "ufs_mem"); QEMU virt has none
UFS, UFS_SIZE = 0x01d84000, 0x3000
TIMEBASE = 19200000
VTIMER_INTID = 19
# QEMU virt (-M virt,gic-version=3 -cpu cortex-a76): GICD/GICR and the generic timer's CNTFRQ
QEMU_GICD, QEMU_GICR, QEMU_TIMEBASE = 0x08000000, 0x080a0000, 62500000
QEMU_VTIMER_INTID = 27

# Google Pixel 1 (sailfish, MSM8996), from its live FDT and shim probes (NOTES.md).
PIXEL1 = dict(
    phys_base=0x100000000, mem_size=0x7e550000,  # upper DDR bank, no carve-outs
    gicd=0x9bc0000, gicr=0x9c00000, gicr_stride=0x40000,  # not the usual 0x20000
    vtimer=27,  # standard PPI numbering here (sweet: 19)
    fb=0xc0001000, fb_size=0x31ff000, fb_w=1080, fb_h=1920, fb_bpp=24,
    fb_kickoff=0x90201c,  # command-mode panel: MDP CTL0 START sends a frame
    ufs=0x624000, ufs_size=0x2500,
    # MPIDR, cluster, max clock: 2 x 1.6 GHz + 2 x 2.15 GHz Kryo
    cpus=[(0x0, 0, 1593600000), (0x1, 0, 1593600000),
          (0x100, 1, 2150400000), (0x101, 1, 2150400000)],
)

# Oukitel WP210 Pro (MT6895), from its vendor_boot FDT, the live /chosen and
# the bare-metal shim's probes (wp210/README.md in this repo).
WP210 = dict(
    # 12 GB phone. /proc/iomem "System RAM" has one clean block with no
    # carve-outs: 0x1c0000000-0x33fdfffff (6 GB). Use 4 GB of it for now.
    phys_base=0x1c0000000, mem_size=0x100000000,
    gicd=0x0c000000, gicr=0x0c040000, gicr_stride=0x20000,  # GICv3, standard stride
    vtimer=27,              # FDT timer: virtual timer is PPI 11 -> INTID 27
    timebase=13000000,      # CNTFRQ read by the shim on the phone
    # Boot-logo framebuffer from /chosen atag,videolfb-*: 3 buffers of
    # 1088x2432 (LK alignment), but the panel scans rows of 1080 pixels.
    fb=0xfe1af000, fb_size=0x1e50000, fb_w=1080, fb_h=2412, fb_bpp=32,
    fb_stride=1080 * 4, fb_buf_stride=1088 * 2432 * 4,
    # NT37705 command-mode panel behind a dual display pipe. A frame is sent by:
    # ungating every MMSYS clock (CG_CLR at +0x108/+0x118/+0x1a8 of both MMSYS),
    # pulsing both mutex EN registers 0 -> 1, then DSI_START 0 -> 1.
    mmsys=(0x14000000, 0x14400000), mutex_en=(0x14001020, 0x14401020), dsi_start=0x14017000,
    # UFSHCI (MediaTek, left initialised by LK). Partitions are on LUN 2.
    ufs=0x112b0000, ufs_size=0x4000,
    # MPIDR, cluster, clock (FDT values): 4 x Cortex-A55, 4 x Cortex-A78
    cpus=[(0x000, 0, 1700000000), (0x100, 0, 1700000000), (0x200, 0, 1700000000), (0x300, 0, 1700000000),
          (0x400, 1, 2171000000), (0x500, 1, 2171000000), (0x600, 1, 2171000000), (0x700, 2, 2171000000)],
)

BOOT_MANIFEST_HASH = hashlib.sha384(b'sweet boot manifest').digest()

# The iOS userland is the iPhone X (iPhone10,3 / D22AP) IPSW. MobileGestalt
# derives product type, device class, home-button-less UI, artwork etc. from
# the root identity and /product of the real D22AP device tree. That tree is
# an Apple artifact (kept out of git): extract it from the IPSW with
#   tools/remotezip.py URL DeviceTree.d22ap.im4p DIR
#   ipsw img4 im4p extract DIR/Firmware/all_flash/DeviceTree.d22ap.im4p -o d22ap.adt
D22AP_ADT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../research/ipsw-x/d22ap.adt')
# Pixel 1: iPhone 8 (iPhone10,1 / D20AP) userland, iPhone_4.7_P3 IPSW, same way:
#   tools/remotezip.py URL DeviceTree.d20ap DIR; tools/adt.py unwrap DIR/.../DeviceTree.d20ap.im4p d20ap.adt
D20AP_ADT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../research/ipsw-8/d20ap.adt')


def d22ap_product(path=D22AP_ADT):
    """/product properties of the real D22AP tree, without the syscfg
    placeholders iBoot would fill in (flag bit set) and the node bookkeeping."""
    if not os.path.exists(path):
        print(f'warning: {path} missing, no /product node', file=sys.stderr)
        return None
    root, _ = adt.parse(open(path, 'rb').read())
    for c in root.children:
        if dict((k, v) for k, f, v in c.props).get('name') == b'product\0':
            return [(k, v) for k, f, v in c.props if not f and k not in ('name', 'AAPL,phandle')]
    raise SystemExit(f'{path}: no /product node')

u32 = lambda *v: struct.pack('<%dI' % len(v), *v)
u64 = lambda *v: struct.pack('<%dQ' % len(v), *v)
cstr = lambda s: s.encode() + b'\0'


def node(name, props=(), children=()):
    n = adt.Node()
    n.props = [('name', 0, cstr(name))] + [(k, 0, v) for k, v in props]
    n.children = list(children)
    return n


def build(seed=None, qemu=False, highmem=False, pixel1=False, wp210=False):
    """qemu=True: same tree, but with QEMU virt's GIC addresses and CNTFRQ (tools/qemu-sweet.py)."""
    phys_base, mem_size = (HIGH_PHYS_BASE, HIGH_MEM_SIZE) if highmem else (PHYS_BASE, MEM_SIZE)
    gicd, gicr, timebase = (QEMU_GICD, QEMU_GICR, QEMU_TIMEBASE) if qemu else (GICD, GICR, TIMEBASE)
    vtimer = QEMU_VTIMER_INTID if qemu else VTIMER_INTID
    if pixel1:
        P = PIXEL1
        phys_base, mem_size, gicd, gicr, vtimer = P['phys_base'], P['mem_size'], P['gicd'], P['gicr'], P['vtimer']
    if wp210:
        W = WP210
        phys_base, mem_size, gicd, gicr, vtimer = W['phys_base'], W['mem_size'], W['gicd'], W['gicr'], W['vtimer']
        timebase = W['timebase']
    # the WP210 presents the same iPhone 8 userland identity as the Pixel 1
    iphone8 = pixel1 or wp210
    seed = seed if seed is not None else os.urandom(64)
    phandle = iter(range(1, 1000))
    ph = lambda: ('AAPL,phandle', u32(next(phandle)))

    chosen = node('chosen', [
        ph(),
        ('dram-base', u64(phys_base)),
        ('dram-size', u64(mem_size)),
        ('random-seed', seed),
        ('debug-enabled', u32(1)),
        ('firmware-version', cstr('sweet-shim')),
        ('system-firmware-version', cstr('sweet-shim')),
        # iBoot's SHA-384 of the boot manifest; /sbin/mount -P 1 exits unless
        # it exists (bind mounts /private/preboot/<hex>/usr/standalone/firmware,
        # tolerating a missing directory). Fixed stand-in value.
        ('boot-manifest-hash', BOOT_MANIFEST_HASH),
        # libimg4 (cryptexd) aborts "failed to get crypto algorithm" without
        # it; real A11+ device trees say sha2-384.
        ('crypto-hash-method', cstr('sha2-384')),
        # MobileGestalt's screen class: display-scale (u32, default 0) comes
        # from /chosen, the pixel size from IOMobileFramebuffer. Scale 0 makes
        # SpringBoard's FBSDisplayMode "infxinf@0x" invalid. 1080x2400 @3x =
        # 360x800 points (like iPhone X class devices); iPhone 8: 750x1334 @2x.
        ('display-scale', u32(2 if iphone8 else 3)),
        # XNU derives IOPlatformUUID (gethostuuid) from these on arm; without
        # them CFPreferences cannot use kCFPreferencesCurrentHost (no ByHost
        # files), so e.g. DataMigration never records LastSystemVersion and
        # migrates on every boot. Synthetic ECID (not the phone's); chip-id
        # of the A11 that the iPhone X userland expects.
        ('unique-chip-id', struct.pack('<Q', SWEET_ECID)),
        ('chip-id', u32(0x8015)),
        # MAC addresses iBoot copies from syscfg (WMac/BMac). MobileGestalt's
        # WifiAddress (part of the A11 UniqueDeviceID) reads /chosen first,
        # else waits forever for an IONetworkController (Pixel 1: lsd's first
        # database seed hung there). Synthetic, locally administered.
        ('mac-address-wifi0', bytes.fromhex('02005e77ee10')),
        ('mac-address-bluetooth0', bytes.fromhex('02005e77ee11')),
        # Security status as on a dev-fused, undemoted board (tuple 0,0,1,1):
        # MobileGestalt reads these from /chosen, and mobileactivationd's
        # DeviceType then takes its native "Hactivation" branch (state
        # Activated without an activation record; no SEP, no baseband here).
        ('certificate-production-status', u32(0)),
        ('effective-production-status-ap', u32(0)),
        ('certificate-security-mode', u32(1)),
        ('effective-security-mode-sep', u32(1)),
    ], [node('memory-map', [ph()]),
        # Local boot policy (kern_csr.c): SIP relaxed like `csrutil disable`
        # (lp-sip0: untrusted kexts, unrestricted FS, task_for_pid, kernel
        # debugger, dtrace, nvram), lp-sip1: unauthenticated (unsealed) root.
        # The iOS shared cache is in no trust cache, so dyld can only map it
        # with CSR_ALLOW_UNRESTRICTED_FS (vm_unix.c shared region checks).
        node('asmb', [ph(), ('lp-sip0', u64(0x6f)), ('lp-sip1', u32(1))])])

    # SWEET SMP: all eight cores in physical-core order (0-5 Cortex-A55,
    # 6-7 Cortex-A76), one homogeneous cluster. The kernel defaults to one
    # and uses cpus=N to select an initial prefix (N <= 8).
    # QEMU retains its original single-CPU tree: its MPIDRs differ from sweet.
    cpu_nodes = []
    for core in range(1 if qemu else 8):
        if pixel1 or wp210:
            break
        cpu_nodes.append(node(f'cpu{core}', [
            ph(),
            ('device_type', cstr('cpu')),
            ('compatible', cstr('qcom,kryo470') + cstr('ARM,v8')),
            ('reg', u32(core << 8)),  # actual MPIDR Aff1:Aff0, NOT logical ID
            ('cpu-id', u32(core)),   # descriptive: XNU assigns IDs by DT order
            ('cluster-id', u32(0)),  # descriptive; see ml_parse_cpu_topology
            ('cluster-type', u32(0)),  # homogeneous CLUSTER_TYPE_SMP, not AMP
            ('die-cluster-id', u32(0)),
            ('cluster-core-id', u32(core)),
            ('l2-cache-id', u32(core)),  # distinct per-core L2 nodes in live FDT
            ('l3-cache-id', u32(0)),     # shared L3
            ('state', cstr('running' if core == 0 else 'stopped')),
            ('timebase-frequency', u32(timebase)),
            ('clock-frequency', u32(2304000000 if core >= 6 else 1804800000)),
            ('bus-frequency', u32(100000000)),
            ('memory-frequency', u32(1866000000)),
            ('peripheral-frequency', u32(timebase)),
            ('fixed-frequency', u32(timebase)),
        ]))
    # Pixel 1: 2 + 2 Kryo (same core, different clocks) as one SMP cluster too.
    for core, (mpidr, cluster, hz) in enumerate(PIXEL1['cpus'] if pixel1 else []):
        cpu_nodes.append(node(f'cpu{core}', [
            ph(),
            ('device_type', cstr('cpu')),
            ('compatible', cstr('qcom,kryo') + cstr('ARM,v8')),
            ('reg', u32(mpidr)),
            ('cpu-id', u32(core)),
            ('cluster-id', u32(0)),
            ('cluster-type', u32(0)),
            ('die-cluster-id', u32(0)),
            ('cluster-core-id', u32(core)),
            ('l2-cache-id', u32(cluster)),  # one L2 per pair
            ('state', cstr('running' if core == 0 else 'stopped')),
            ('timebase-frequency', u32(timebase)),
            ('clock-frequency', u32(hz)),
            ('bus-frequency', u32(100000000)),
            ('memory-frequency', u32(1866000000)),
            ('peripheral-frequency', u32(timebase)),
            ('fixed-frequency', u32(timebase)),
        ]))
    # WP210: A55 + A78 (same ISA, ARMv8.2) presented as one SMP cluster as well.
    # --bigfirst: list the boot A55 first, then the four A78s, then the other
    # A55s. XNU numbers CPUs in DT order and cpus=N keeps the first N, so
    # cpus=5 runs the boot core plus all four A78s (the A55s are much slower).
    order = [0, 4, 5, 6, 7, 1, 2, 3] if wp210 and '--bigfirst' in sys.argv else list(range(8))
    for core, idx in enumerate(order if wp210 else []):
        mpidr, cluster, hz = WP210['cpus'][idx]
        cpu_nodes.append(node(f'cpu{core}', [
            ph(),
            ('device_type', cstr('cpu')),
            # 'qcom,kryo' is what the kernel's SweetCPU personality matches
            # (IONameMatch); without an IOCPU for the boot core, boot stalls
            # after the IOKit drivers start.
            ('compatible', cstr('arm,cortex-a78' if idx >= 4 else 'arm,cortex-a55') + cstr('qcom,kryo') + cstr('ARM,v8')),
            ('reg', u32(mpidr)),
            ('cpu-id', u32(core)),
            ('cluster-id', u32(0)),
            ('cluster-type', u32(0)),
            ('die-cluster-id', u32(0)),
            ('cluster-core-id', u32(core)),
            ('l2-cache-id', u32(core)),  # private L2 per core (DynamIQ)
            ('l3-cache-id', u32(0)),     # shared L3
            ('state', cstr('running' if idx == 0 else 'stopped')),
            ('timebase-frequency', u32(timebase)),
            ('clock-frequency', u32(hz)),
            ('bus-frequency', u32(100000000)),
            ('memory-frequency', u32(1866000000)),
            ('peripheral-frequency', u32(timebase)),
            ('fixed-frequency', u32(timebase)),
        ]))
    cpus = node('cpus', [ph(), ('#address-cells', u32(1)),
                         ('#size-cells', u32(0))], cpu_nodes)

    gic = node('gic', [
        ph(),
        ('compatible', cstr('arm,gic-v3')),
        ('interrupt-controller', b''),
        ('virtual-timer-intid', u32(vtimer)),
        ('reg', u64(gicd - SOC_BASE, GICD_SIZE, gicr - SOC_BASE, GICR_SIZE)),
    ] + ([('redistributor-stride', u32(PIXEL1['gicr_stride']))] if pixel1 else [])
      + ([('redistributor-stride', u32(WP210['gicr_stride']))] if wp210 else []))
    arm_io = node('arm-io', [
        ph(),
        ('device_type', cstr('sweet-io')),
        ('compatible', cstr('sweet-io') + cstr('arm-io')),
        ('#address-cells', u32(2)),
        ('#size-cells', u32(2)),
        ('ranges', u64(0, SOC_BASE, 0x100000000 - SOC_BASE)),
    ], [gic,
        # No hardware: watchdogd checks IODeviceTree:/arm-io/wdt for no-pmu and
        # otherwise crashes trying to set the PMU boot stage (customer builds
        # ignore the -wdt_no_pmu boot-arg).
        node('wdt', [ph(), ('no-pmu', u32(1))]),
        # Main display: IOMobileFramebuffer.framework counts /arm-io children
        # with this device_type and reads the canvas size from the node
        # (the presented iPhone X size, see SweetFramebuffer.cpp);
        # the kernel's AppleCLCD matches the compatible string.
        node('disp0', [
            ph(),
            ('device_type', cstr('display-subsystem')),
            ('compatible', cstr('sweet,display')),
            ('canvas-width', u32(750 if iphone8 else 1125)),
            ('canvas-height', u32(1334 if iphone8 else 2436)),
        ])] + ([
        # Wi-Fi (bsd/dev/sailfish_wlan.c, QCA6174 on PCIe; on the WP210 the
        # MT6895's Wi-Fi in bsd/dev/sweet_keys.c behind the same SailfishWLAN):
        # launchd starts wifid only if the tree has a node named wlan (without
        # it the WP210's Settings showed Wi-Fi off, 0287). No kernel driver
        # matches the node. The WP210 images use notes/adt/wp210-bigfirst-wlan.adt
        # (tools/adt-add-wlan.py on wp210-bigfirst.adt: same seed and phandles).
        node('wlan', [
            ph(),
            ('device_type', cstr('wlan')),
            ('compatible', cstr('wlan-pcie,sailfish')),
        ])] if pixel1 or wp210 else []))

    fbcon = node('sweet-fbcon', [
        ph(),
        ('reg', u64(FB, FB_SIZE)),
        ('width', u32(FB_W)),
        ('height', u32(FB_H)),
        ('stride', u32(FB_STRIDE)),
    ])
    if pixel1:
        P = PIXEL1
        fbcon = node('sweet-fbcon', [
            ph(),
            ('reg', u64(P['fb'], P['fb_size'])),
            ('width', u32(P['fb_w'])),
            ('height', u32(P['fb_h'])),
            ('stride', u32(P['fb_w'] * P['fb_bpp'] // 8)),
            ('bits-per-pixel', u32(P['fb_bpp'])),
            # write 1 here after drawing: the panel only refreshes on request
            ('kickoff-reg', u64(P['fb_kickoff'])),
        ])

    if wp210:
        W = WP210
        fbcon = node('sweet-fbcon', [
            ph(),
            ('reg', u64(W['fb'], W['fb_size'])),
            ('width', u32(W['fb_w'])),
            ('height', u32(W['fb_h'])),
            ('stride', u32(W['fb_stride'])),
            ('bits-per-pixel', u32(W['fb_bpp'])),
            # Not read by any kernel code yet: the wp210 fbcon patch will use
            # these to push a frame to the command-mode panel (see WP210 above).
            ('mtk,buffer-stride', u32(W['fb_buf_stride'])),
            ('mtk,mmsys', u64(*W['mmsys'])),
            ('mtk,mutex-en', u64(*W['mutex_en'])),
            ('mtk,dsi-start', u64(W['dsi_start'])),
        ])

    # bsd/dev/sweet_ufs.c: the UFS host ABL leaves running (absolute physical reg).
    ufs = node('sweet-ufs', [
        ph(),
        ('compatible', cstr('mediatek,ufshci') if wp210 else cstr('qcom,ufshc')),
        ('reg', u64(PIXEL1['ufs'], PIXEL1['ufs_size']) if pixel1 else
                u64(WP210['ufs'], WP210['ufs_size']) if wp210 else u64(UFS, UFS_SIZE)),
    ])

    # pmap_compute_max_asids requires the node even when no overrides are set.
    # An absent pmap-max-asids property selects XNU's own MAX_ASIDS default.
    # No effaceable storage: keybagd then reads /private/var/keybags/systembag.kb
    # as a plain plist instead of decrypting it with the effaceable key.
    defaults = node('defaults', [ph(), ('no-effaceable-storage', u32(1))])

    # MobileGestalt HomeButtonType = IODeviceTree:/buttons home-button-type
    # (D22AP: 2, no Home button; absent = 0 = Home-button device).
    buttons = node('buttons', [
        ph(),
        ('button-names', cstr('volup') + cstr('voldown') + cstr('hold')),
        ('home-button-type', u32(1 if iphone8 else 2)),  # iPhone 8: Home button
        ('opposed-power-vol-buttons', u32(1)),
    ])

    product_props = d22ap_product(D20AP_ADT if iphone8 else D22AP_ADT)
    if iphone8 and product_props:
        # The Pixel panel is sRGB, and with "P3" iOS picks deep-color snapshot
        # surfaces (MaterialKit b3a8, CA w30r) that CoreAnimation's CPU renderer
        # cannot draw into: the dock / App Library backgrounds stayed white.
        product_props = [(k, cstr('sRGB') if k in ('artwork-display-gamut', 'display-gamut') else v)
                         for k, v in product_props]
    product = [node('product', [ph()] + product_props)] if product_props else []

    # Identity of the iPhone X whose userland runs here: compatible[0] is
    # hw.model/hw.target (D22AP), model is hw.machine/hw.product
    # (iPhone10,3). 'xiaomi,sweet' stays for SweetPlatformExpert matching.
    # Pixel 1 keeps 'xiaomi,sweet' for the same kernel matching (one platform expert).
    ident = (('D20AP', 'iPhone10,1', 'D20', 'google,sailfish', 'qcom,msm8996') if pixel1 else
             ('D20AP', 'iPhone10,1', 'D20', 'oukitel,wp210', 'mediatek,mt6895') if wp210 else
             ('D22AP', 'iPhone10,3', 'D22', 'xiaomi,sweet', 'qcom,sm7150'))
    compat = cstr(ident[0]) + cstr(ident[1]) + cstr('xiaomi,sweet')
    if pixel1 or wp210:
        compat += cstr(ident[3])
    return node('device-tree', [
        ph(),
        ('compatible', compat + cstr(ident[4]) + cstr('AppleARM')),
        ('model', cstr(ident[1])),
        ('target-type', cstr(ident[2])),
        ('target-sub-type', cstr(ident[0])),
        ('manufacturer', cstr('Apple Inc.')),
        ('#address-cells', u32(2)),
        ('#size-cells', u32(2)),
    ], [chosen, defaults, cpus, arm_io, fbcon, buttons] + product + ([] if qemu else [ufs]))


if __name__ == '__main__':
    root = build(qemu='--qemu' in sys.argv, highmem='--highmem' in sys.argv, pixel1='--pixel1' in sys.argv,
                 wp210='--wp210' in sys.argv)
    blob = adt.serialize(root)
    open(sys.argv[1], 'wb').write(blob)
    if '--dump' in sys.argv:
        adt.dump(adt.parse(blob)[0])
    print(f'{sys.argv[1]}: {len(blob)} bytes', file=sys.stderr)
