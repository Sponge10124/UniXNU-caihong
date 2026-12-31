// Adapted from qarzis/ios-waffle b367a533ec01b62a146f9907ca87a31008beecf3 kernel/files/bsd/dev/waffle_wlan.c
#define PARF_PHYS               0x01c00000UL
#define PARF_SIZE               0x3000UL
#define PHY_PHYS                0x01c06000UL
#define PHY_SIZE                0x2000UL
#define DBI_PHYS                0x60000000UL    /* the root port's own configuration space and the core's registers */
#define ELBI_OFFSET             0xf20UL
#define ATU_PHYS                0x60001000UL    /* "iatu": unrolled, outbound region i at i << 9 */
#define CONF_PHYS               0x60100000UL    /* "conf": where configuration requests go out */
static void
pin_set(unsigned pin, uint32_t cfg, int out)
{
	vm_offset_t c = pin_cfg(pin);

	if (rd(c) & CFG_EGPIO_PRESENT) {
		cfg |= CFG_EGPIO_ENABLE;
	}
	if (out >= 0) {
		wr(c + 4, out ? IO_OUT : 0);    /* the level first, so that the pin does not glitch */
	}
	wr(c, cfg);
}
static bool
gdsc_on(uint32_t gdscr, uint32_t collapse_bit, const char *name)
{
	uint32_t last;

	wr(gccr(GCC_COLLAPSE_VOTE), rd(gccr(GCC_COLLAPSE_VOTE)) & ~collapse_bit);
	if (!wait_for(gccr(gdscr) + 4, GDSC_CFG_UP_COMPLETE, GDSC_CFG_UP_COMPLETE, 5000, &last) ||
	    !wait_for(gccr(gdscr), GDSC_PWR_ON, GDSC_PWR_ON, 5000, NULL)) {
		say("%s's power domain did not come on: GDSCR %#x, cfg %#x\n", name, rd(gccr(gdscr)), last);
		return false;
	}
	wr(gccr(gdscr), rd(gccr(gdscr)) | GDSC_RETAIN_FF);
	say("  %s's power domain on: GDSCR %#x\n", name, rd(gccr(gdscr)));
	return true;
}

static bool
branch_on(const struct branch *b)
{
	uint32_t last;

	wr(gccr(b->vote), rd(gccr(b->vote)) | 1u << b->bit);
	/* with hardware gating on, CLK_OFF says only that nobody uses the clock right now (clk-branch.c) */
	if (b->halt_check && !(rd(gccr(b->cbcr)) & CBCR_HW_CTL) && !wait_for(gccr(b->cbcr), CBCR_OFF, 0, 2000, &last)) {
		say("the clock %s does not run: CBCR %#x\n", b->name, last);
		return false;
	}
	return true;
}

/* a root clock generator to (source, divider field), and the update taken */
static bool
rcg_set(uint32_t rcg, uint32_t cfg, const char *name)
{
	uint32_t last;

	if ((rd(gccr(rcg) + 4) & 0x71f) == cfg) {
		return true;
	}
	wr(gccr(rcg) + 4, (rd(gccr(rcg) + 4) & ~0x371fu) | cfg);
	wr(gccr(rcg), rd(gccr(rcg)) | RCG_UPDATE);
	if (!wait_for(gccr(rcg), RCG_UPDATE, 0, 2000, &last)) {
		say("the clock source %s did not take its new setting: cmd %#x\n", name, last);
		return false;
	}
	return true;
}

static void
bcr_pulse(uint32_t bcr)
{
	wr(gccr(bcr), 1);
	wait_us(1000);
	wr(gccr(bcr), 0);
	wait_us(1000);
}

/* step 3 */
static bool
pcie_power_on(void)
{
	if (!gdsc_on(GCC_PCIE_0_GDSCR, 1u << 0, "PCIe0") || !gdsc_on(GCC_PCIE_0_PHY_GDSCR, 1u << 3, "PCIe0 PHY")) {
		return false;
	}
	/* the pipe clock from the crystal until the PHY makes its own */
	wr(gccr(GCC_PCIE_0_PIPE_MUX), (rd(gccr(GCC_PCIE_0_PIPE_MUX)) & ~3u) | 2);
	if (!rcg_set(GCC_PCIE_0_AUX_RCG, 0x001, "aux (19.2 MHz)") || !rcg_set(GCC_PCIE_0_RCHNG_RCG, 0x605, "rchng (100 MHz)")) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(branches) / sizeof(branches[0]); i++) {
		if (!branch_on(&branches[i])) {
			return false;
		}
	}
	say("  the clocks run\n");
	wr(tcsr_clkref, rd(tcsr_clkref) | 1);
	wait_us(100);
	say("  the reference clock's gate open: %#x\n", rd(tcsr_clkref));
	bcr_pulse(GCC_PCIE_0_BCR);
	bcr_pulse(GCC_PCIE_0_PHY_BCR);
	say("  the controller and the PHY reset\n");
	return true;
}

/* ---- the controller and the PHY -------------------------------------------------------------------- */

#define PARF_SYS_CTRL           0x00
#define PARF_PM_CTRL            0x20
#define PARF_PHY_CTRL           0x40
#define PARF_MHI_CLOCK_RESET    0x174
#define PARF_AXI_MSTR_WR_HALT   0x1a8
#define PARF_LTSSM              0x1b0
#define PARF_INT_ALL_STATUS     0x224
#define PARF_DBI_BASE           0x350           /* _V2, and its high word after */
#define PARF_SLV_ADDR_SIZE      0x358           /* _V2, and its high word after */
#define PARF_ATU_BASE           0x634
#define PARF_DEVICE_TYPE        0x1000
#define DEVICE_TYPE_RC          4
#define PHY_TEST_PWR_DOWN       (1u << 0)
#define MAC_PHY_POWERDOWN_MUX   (1u << 29)
#define MHI_CLOCK_BYPASS        (1u << 4)
#define REQ_NOT_ENTR_L1         (1u << 5)
#define AXI_HALT_EN             (1u << 31)
#define LTSSM_EN                (1u << 8)
#define INT_LINK_UP             (1u << 13)
#define ELBI_SYS_STTS           0x08            /* bit 10: the link is up (XMLH_LINK_UP) */

#define DBI_PORT_DEBUG0         0x728           /* [5:0] the LTSSM's state: 0x11 = L0 */
#define DBI_PORT_DEBUG1         0x72c           /* bit 4 link up, bit 29 in training */
#define ATU_CTRL1               0x00
#define ATU_CTRL2               0x04
#define ATU_LOWER_BASE          0x08
#define ATU_UPPER_BASE          0x0c
#define ATU_LIMIT               0x10
#define ATU_LOWER_TARGET        0x14
#define ATU_UPPER_TARGET        0x18
#define ATU_TYPE_MEM            0
#define ATU_TYPE_CFG0           4
#define ATU_ENABLE              (1u << 31)

#define PHY_SW_RESET            0x200           /* the PCS's registers (QMP v6) */
#define PHY_PCS_STATUS1         0x214           /* bit 6: PHYSTATUS, 0 = the PHY is ready ("qcom,phy-status-offset/-bit") */
#define PHY_POWER_DOWN          0x240
#define PHY_START               0x244

/* "qcom,phy-sequence" of the device tree's pcie@1c00000, in order: (offset, value); every delay is 0 */
static const struct {
	uint16_t offset;
	uint8_t value;
} phy_sequence[] = {
	{ 0x240, 0x3 }, { 0xc0, 0x1 }, { 0xcc, 0x62 }, { 0xd0, 0x2 }, { 0x60, 0xf8 }, { 0x64, 0x1 }, { 0x0, 0x93 },
	{ 0x4, 0x1 }, { 0xe0, 0x90 }, { 0xe4, 0x82 }, { 0xf4, 0x7 }, { 0x70, 0x2 }, { 0x10, 0x2 }, { 0x74, 0x16 },
	{ 0x14, 0x16 }, { 0x78, 0x36 }, { 0x18, 0x36 }, { 0x110, 0x8 }, { 0xbc, 0xa }, { 0x120, 0x42 }, { 0x80, 0x4 },
	{ 0x84, 0xd }, { 0x20, 0xa }, { 0x24, 0x1a }, { 0x88, 0x41 }, { 0x28, 0x34 }, { 0x90, 0xab }, { 0x94, 0xaa },
	{ 0x98, 0x1 }, { 0x30, 0x55 }, { 0x34, 0x55 }, { 0x38, 0x1 }, { 0x140, 0x14 }, { 0x164, 0x34 }, { 0x3c, 0x1 },
	{ 0x1c, 0x4 }, { 0x174, 0x16 }, { 0x1bc, 0xf }, { 0x170, 0xa0 }, { 0x11a4, 0x38 }, { 0x10dc, 0x11 }, { 0x1160, 0xbf },
	{ 0x1164, 0xbf }, { 0x1168, 0xb7 }, { 0x116c, 0xea }, { 0x115c, 0x3f }, { 0x1174, 0x5c }, { 0x1178, 0x9c },
	{ 0x117c, 0x1a }, { 0x1180, 0x89 }, { 0x1170, 0xdc }, { 0x1188, 0x94 }, { 0x118c, 0x5b }, { 0x1190, 0x1a },
	{ 0x1194, 0x89 }, { 0x10cc, 0x0 }, { 0x1008, 0x9 }, { 0x1014, 0x5 }, { 0x104c, 0x8 }, { 0x1050, 0x8 },
	{ 0x10d8, 0xf }, { 0x1118, 0x1c }, { 0x10f8, 0x7 }, { 0x11f8, 0x8 }, { 0x1600, 0x0 }, { 0xe84, 0x15 },
	{ 0xe90, 0x3f }, { 0xee4, 0x2 }, { 0xe40, 0x9 }, { 0xe3c, 0x15 }, { 0x19a4, 0x38 }, { 0x18dc, 0x11 },
	{ 0x1960, 0xbf }, { 0x1964, 0xbf }, { 0x1968, 0xb7 }, { 0x196c, 0xea }, { 0x195c, 0x3f }, { 0x1974, 0x5c },
	{ 0x1978, 0x9c }, { 0x197c, 0x1a }, { 0x1980, 0x89 }, { 0x1970, 0xdc }, { 0x1988, 0x94 }, { 0x198c, 0x5b },
	{ 0x1990, 0x1a }, { 0x1994, 0x89 }, { 0x18cc, 0x0 }, { 0x1808, 0x9 }, { 0x1814, 0x5 }, { 0x184c, 0x8 },
	{ 0x1850, 0x8 }, { 0x18d8, 0xf }, { 0x1918, 0x1c }, { 0x18f8, 0x7 }, { 0x19f8, 0x8 }, { 0x1684, 0x15 },
	{ 0x1690, 0x3f }, { 0x16e4, 0x2 }, { 0x1640, 0x9 }, { 0x163c, 0x15 }, { 0x2dc, 0x5 }, { 0x388, 0x77 }, { 0x398, 0xb },
	{ 0x6a4, 0x1e }, { 0x6f4, 0x27 }, { 0x3e0, 0xf }, { 0x60c, 0x1d }, { 0x614, 0x7 }, { 0x620, 0xc1 }, { 0x694, 0x0 },
	{ 0x3d0, 0x8c }, { 0x368, 0x17 }, { 0x370, 0x2e }, { 0x200, 0x0 }, { 0x244, 0x3 },
};

static void
pcie_show(const char *when)
{
	uint32_t ltssm = rd(parf + PARF_LTSSM);

	say("controller %s: device type %u, PHY control %#x, sys control %#x, LTSSM %#x (training %s), int status %#x; "
	    "DBI base %#x, ATU base %#x; PHY: status %#x, power-down %#x, start %#x, reset %#x\n", when,
	    rd(parf + PARF_DEVICE_TYPE), rd(parf + PARF_PHY_CTRL), rd(parf + PARF_SYS_CTRL), ltssm,
	    ltssm & LTSSM_EN ? "on" : "off", rd(parf + PARF_INT_ALL_STATUS), rd(parf + PARF_DBI_BASE), rd(parf + PARF_ATU_BASE),
	    rd(phy + PHY_PCS_STATUS1), rd(phy + PHY_POWER_DOWN), rd(phy + PHY_START), rd(phy + PHY_SW_RESET));
}

static void
link_show(const char *when)
{
	say("link %s: LTSSM state %#x, debug1 %#x (%s%s), ELBI status %#x, PARF int status %#x\n", when,
	    rd(dbi + DBI_PORT_DEBUG0) & 0x3f, rd(dbi + DBI_PORT_DEBUG1),
	    rd(dbi + DBI_PORT_DEBUG1) & (1u << 4) ? "up" : "down", rd(dbi + DBI_PORT_DEBUG1) & (1u << 29) ? ", in training" : "",
	    rd(dbi + ELBI_OFFSET + ELBI_SYS_STTS), rd(parf + PARF_INT_ALL_STATUS));
}

/* an outbound region of the iATU */
static bool
atu_region(unsigned index, uint32_t type, uint64_t base, uint32_t size, uint64_t target)
{
	vm_offset_t r = atu + ((vm_offset_t)index << 9);
	uint32_t last;

	wr(r + ATU_LOWER_BASE, (uint32_t)base);
	wr(r + ATU_UPPER_BASE, (uint32_t)(base >> 32));
	wr(r + ATU_LIMIT, (uint32_t)(base + size - 1));
	wr(r + ATU_LOWER_TARGET, (uint32_t)target);
	wr(r + ATU_UPPER_TARGET, (uint32_t)(target >> 32));
	wr(r + ATU_CTRL1, type);
	wr(r + ATU_CTRL2, ATU_ENABLE);
	if (!wait_for(r + ATU_CTRL2, ATU_ENABLE, ATU_ENABLE, 1000, &last)) {
		say("the iATU's region %u stays off (%#x)\n", index, last);
		return false;
	}
	return true;
}

/* step 4 */
static bool
pcie_link_up(void)
{
	uint32_t last, waited;

	announce("step 4: the controller to root complex mode; the PHY's sequence; PERST# held low, CLKREQ# to the controller");
	pin_set(PIN_PERST, CFG_DRIVE_MA(2) | CFG_PULL_DOWN | CFG_OUTPUT, 0);
	pin_set(PIN_CLKREQ, CFG_FUNC(1) | CFG_DRIVE_MA(2) | CFG_PULL_UP, -1);
	pin_set(PIN_WAKE, CFG_DRIVE_MA(2) | CFG_PULL_UP, -1);
	wr(parf + PARF_DEVICE_TYPE, DEVICE_TYPE_RC);
	wr(parf + PARF_PHY_CTRL, rd(parf + PARF_PHY_CTRL) & ~PHY_TEST_PWR_DOWN);
	wr(parf + PARF_DBI_BASE, (uint32_t)DBI_PHYS);
	wr(parf + PARF_DBI_BASE + 4, 0);
	wr(parf + PARF_ATU_BASE, (uint32_t)ATU_PHYS);
	wr(parf + PARF_ATU_BASE + 4, 0);
	wr(parf + PARF_SLV_ADDR_SIZE, 0);
	wr(parf + PARF_SLV_ADDR_SIZE + 4, 0x80000000u);
	wr(parf + PARF_SYS_CTRL, rd(parf + PARF_SYS_CTRL) & ~MAC_PHY_POWERDOWN_MUX);
	wr(parf + PARF_MHI_CLOCK_RESET, rd(parf + PARF_MHI_CLOCK_RESET) | MHI_CLOCK_BYPASS);
	wr(parf + PARF_PM_CTRL, rd(parf + PARF_PM_CTRL) & ~REQ_NOT_ENTR_L1);
	wr(parf + PARF_AXI_MSTR_WR_HALT, rd(parf + PARF_AXI_MSTR_WR_HALT) | AXI_HALT_EN);
	pcie_show("in root complex mode");

	/* the sequence but its last two writes (the PHY out of reset, started): those after the pipe clock */
	for (unsigned i = 0; i + 2 < sizeof(phy_sequence) / sizeof(phy_sequence[0]); i++) {
		wr(phy + phy_sequence[i].offset, phy_sequence[i].value);
	}
	say("  the PHY's %lu writes done; the pipe clock to the PHY's\n", sizeof(phy_sequence) / sizeof(phy_sequence[0]) - 2);
	wr(gccr(GCC_PCIE_0_PIPE_MUX), rd(gccr(GCC_PCIE_0_PIPE_MUX)) & ~3u);
	wr(gccr(GCC_VOTE_2), rd(gccr(GCC_VOTE_2)) | 1u << PIPE_BIT);
	for (unsigned i = sizeof(phy_sequence) / sizeof(phy_sequence[0]) - 2; i < sizeof(phy_sequence) / sizeof(phy_sequence[0]); i++) {
		wr(phy + phy_sequence[i].offset, phy_sequence[i].value);
	}
	if (!wait_for(phy + PHY_PCS_STATUS1, 1u << 6, 0, 20000, &last)) {
		say("the PHY is not ready after 20 ms: status %#x\n", last);
		pcie_show("with the PHY not ready");
		return false;
	}
	say("  the PHY is ready (status %#x); the pipe clock: CBCR %#x\n", last, rd(gccr(PIPE_CBCR)));

	/* the root port: buses 0 / 1..1, no bus mastering; and its own link capabilities */
	say("  root port %04x:%04x, class %#x\n", rd(dbi) & 0xffff, rd(dbi) >> 16, rd(dbi + 8) >> 8);
	wr(dbi + 0x18, 0x00010100);
	if (rd(dbi + 4) & 7) return false;

	/* PERST# held 100 ms after the radio had power, at least (pcie-qcom.c, PCIe CEM) */
	waited = 0;
	if (waited < 100) {
		wait_ms(100 - waited);
	}
	announce("step 4: PERST# released, link training on");
	pin_set(PIN_PERST, CFG_DRIVE_MA(2) | CFG_PULL_DOWN | CFG_OUTPUT, 1);
	wait_ms(20);
	wr(parf + PARF_LTSSM, rd(parf + PARF_LTSSM) | LTSSM_EN);
	for (waited = 0; waited < 1000; waited += 10) {
		if ((rd(dbi + DBI_PORT_DEBUG1) & (1u << 4 | 1u << 29)) == 1u << 4) {
			break;
		}
		wait_ms(10);
	}
	link_show(waited < 1000 ? "up" : "NOT up after a second");
	if (waited >= 1000) {
		pin_show(PIN_WLAN_SW_CTRL,"wl-sw-ctrl");
		return false;
	}
	say("  link up after %u ms\n", waited);
	wait_ms(100);           /* before the first configuration request (PCIe: 100 ms after the link) */
	if (rd(atu + ATU_CTRL2) & ATU_ENABLE) return false;
	return atu_region(0, ATU_TYPE_CFG0, CONF_PHYS, 0x100000, 1u << 24);    /* bus 1, device 0, function 0 */
}

// WCN7850 can return PCIe Configuration Request Retry Status after warm reset.
static uint32_t wlanEndpoint(vm_offset_t config) {
    uint32_t id = rd(config);
    for (unsigned i = 0; i < 40 && (id == UINT32_MAX || id == 0 || (id & 0xffff) == 1); ++i) {
        wait_ms(5);
        id = rd(config);
    }
    return id;
}
