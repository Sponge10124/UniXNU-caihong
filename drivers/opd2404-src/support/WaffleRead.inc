// qarzis/ios-waffle b367a533ec01b62a146f9907ca87a31008beecf3 kernel/files/bsd/dev/waffle_wlan.c
#define TLMM_PHYS               0x0f100000UL    /* pinctrl@f000000 + 0x100000 (pinctrl-sm8650.c) */
#define GCC_PHYS                0x00100000UL    /* clock-controller@100000 */
#define TCSR_CLKREF_PHYS        0x01ff1100UL    /* tcsr@1fc0000 + 0x31100: TCSR_PCIE_0_CLKREF_EN, bit 0 */
static vm_offset_t pin_page[4];         /* 16..19 in one mapping (16 KB); then 94, 95, 96 */

/* ---- pins ---------------------------------------------------------------------------------------------- */

#define PIN_WLAN_EN             16
#define PIN_BT_EN               17
#define PIN_SW_CTRL             18
#define PIN_WLAN_SW_CTRL        19
#define PIN_PERST               94
#define PIN_CLKREQ              95
#define PIN_WAKE                96
/* [1:0] pull (0 none, 1 down, 2 keeper, 3 up), [5:2] function, [8:6] drive (mA / 2 - 1), [9] output */
#define CFG_PULL_DOWN           1
#define CFG_PULL_UP             3
#define CFG_FUNC(f)             ((uint32_t)(f) << 2)
#define CFG_DRIVE_MA(ma)        ((uint32_t)((ma) / 2 - 1) << 6)
#define CFG_OUTPUT              (1u << 9)
#define CFG_EGPIO_PRESENT       (1u << 11)      /* pinctrl-msm.c on SM8650: a pin another subsystem may own ... */
#define CFG_EGPIO_ENABLE        (1u << 12)      /* ... and is APPS's only while this is set */
#define IO_IN                   1u
#define IO_OUT                  2u

static vm_offset_t
pin_cfg(unsigned pin)
{
	switch (pin) {
	case 16: case 17: case 18: case 19:
		return pin_page[0] + 0x1000UL * (pin - 16);
	case PIN_PERST:
		return pin_page[1];
	case PIN_CLKREQ:
		return pin_page[2];
	default:
		return pin_page[3];
	}
}
static void
pin_show(unsigned pin, const char *name)
{
	uint32_t cfg = rd(pin_cfg(pin)), io = rd(pin_cfg(pin) + 4);

	say("  gpio%u %-10s cfg %#06x (function %u, pull %u, %u mA, %s%s), reads %u, drives %u\n", pin, name, cfg,
	    cfg >> 2 & 0xf, cfg & 3, ((cfg >> 6 & 7) + 1) * 2, cfg & CFG_OUTPUT ? "output" : "input",
	    cfg & CFG_EGPIO_PRESENT ? (cfg & CFG_EGPIO_ENABLE ? ", eGPIO: ours" : ", eGPIO: not ours") : "", io & IO_IN,
	    io >> 1 & 1);
}
/* an offset of GCC's to the address of one of the three pieces we map */
static vm_offset_t
gccr(uint32_t offset)
{
	if (offset >= 0x6b000 && offset < 0x6d000) {
		return gcc_6b000 + (offset - 0x6b000);
	}
	if (offset >= 0x52000 && offset < 0x53000) {
		return gcc_52000 + (offset - 0x52000);
	}
	return gcc_10000 + (offset - 0x10000);
}

#define GCC_VOTE_0              0x52000         /* APPS's votes for branch clocks */
#define GCC_VOTE_2              0x52008
#define GCC_COLLAPSE_VOTE       0x5214c         /* bit 0 PCIe0's domain collapsed, bit 3 its PHY's */
#define GCC_PCIE_0_BCR          0x6b000
#define GCC_PCIE_0_GDSCR        0x6b004
#define GCC_PCIE_0_PHY_GDSCR    0x6c000
#define GCC_PCIE_0_PHY_BCR      0x6c01c
#define GCC_PCIE_0_PIPE_MUX     0x6b070         /* [1:0]: 0 the PHY's pipe clock, 2 the crystal */
#define GCC_PCIE_0_AUX_RCG      0x6b074         /* 19.2 MHz from the crystal */
#define GCC_PCIE_0_RCHNG_RCG    0x6b058         /* 100 MHz: GPLL0's even output (300 MHz) / 3 */
#define GDSC_SW_COLLAPSE        (1u << 0)
#define GDSC_RETAIN_FF          (1u << 11)
#define GDSC_PWR_ON             (1u << 31)
#define GDSC_CFG_UP_COMPLETE    (1u << 16)      /* in the register after (CFG_GDSCR) */
#define CBCR_ENABLE             (1u << 0)
#define CBCR_HW_CTL             (1u << 1)       /* hardware clock gating on */
#define CBCR_OFF                (1u << 31)
#define RCG_UPDATE              (1u << 0)
#define RCG_ROOT_OFF            (1u << 31)

static const struct branch {
	const char *    name;
	uint32_t        cbcr;
	uint32_t        vote;           /* the vote register, and the bit in it */
	uint32_t        bit;
	bool            halt_check;     /* false: its CBCR does not say (Linux's BRANCH_HALT_SKIP) */
} branches[] = {
	{ "cnoc_pcie_sf_axi",    0x10058, GCC_VOTE_2,  6, true  },
	{ "aggre_noc_pcie_axi",  0x10064, GCC_VOTE_0, 12, false },
	{ "ddrss_pcie_sf_qtb",   0x10074, GCC_VOTE_0, 19, false },
	{ "pcie_0_cfg_ahb",      0x6b038, GCC_VOTE_2,  2, true  },
	{ "pcie_0_aux",          0x6b03c, GCC_VOTE_2,  3, true  },
	{ "pcie_0_mstr_axi",     0x6b02c, GCC_VOTE_2,  1, false },
	{ "pcie_0_slv_axi",      0x6b020, GCC_VOTE_2,  0, true  },
	{ "pcie_0_slv_q2a_axi",  0x6b01c, GCC_VOTE_2,  5, true  },
	{ "pcie_0_phy_rchng",    0x6b054, GCC_VOTE_0, 22, true  },
};
#define PIPE_CBCR               0x6b048         /* gcc_pcie_0_pipe_clk: GCC_VOTE_2 bit 4, runs only once the PHY does */
#define PIPE_BIT                4

static bool
gcc_show(void)
{
	uint32_t collapse = rd(gccr(GCC_COLLAPSE_VOTE)), core = rd(gccr(GCC_PCIE_0_GDSCR)), phy_d = rd(gccr(GCC_PCIE_0_PHY_GDSCR));

	say("  power domains: votes to collapse %#x (PCIe0 %s, its PHY %s); PCIe0 GDSCR %#x cfg %#x (%s), PHY GDSCR %#x cfg %#x (%s)\n",
	    collapse, collapse & 1 ? "collapsed" : "not", collapse & 8 ? "collapsed" : "not", core,
	    rd(gccr(GCC_PCIE_0_GDSCR) + 4), core & GDSC_PWR_ON ? "on" : "off", phy_d, rd(gccr(GCC_PCIE_0_PHY_GDSCR) + 4),
	    phy_d & GDSC_PWR_ON ? "on" : "off");
	for (unsigned i = 0; i < sizeof(branches) / sizeof(branches[0]); i++) {
		const struct branch *b = &branches[i];
		uint32_t cbcr = rd(gccr(b->cbcr));

		say("  %-20s CBCR %#010x (%s%s), voted %s\n", b->name, cbcr, cbcr & CBCR_OFF ? "off" : "running",
		    cbcr & CBCR_HW_CTL ? ", gated by the hardware" : "",
		    rd(gccr(b->vote)) >> b->bit & 1 ? "yes" : "no");
	}
	say("  %-20s CBCR %#010x, voted %s; source (mux) %u\n", "pcie_0_pipe", rd(gccr(PIPE_CBCR)),
	    rd(gccr(GCC_VOTE_2)) >> PIPE_BIT & 1 ? "yes" : "no", rd(gccr(GCC_PCIE_0_PIPE_MUX)) & 3);
	say("  aux RCG cmd %#x cfg %#x; rchng RCG cmd %#x cfg %#x; resets: PCIe0 %#x, its PHY %#x; TCSR clkref %#x\n",
	    rd(gccr(GCC_PCIE_0_AUX_RCG)), rd(gccr(GCC_PCIE_0_AUX_RCG) + 4), rd(gccr(GCC_PCIE_0_RCHNG_RCG)),
	    rd(gccr(GCC_PCIE_0_RCHNG_RCG) + 4), rd(gccr(GCC_PCIE_0_BCR)), rd(gccr(GCC_PCIE_0_PHY_BCR)), rd(tcsr_clkref));
	/* the controller's and the PHY's registers answer only with their domains on and the configuration clocks voted for */
	return (core & GDSC_PWR_ON) && (phy_d & GDSC_PWR_ON) && (rd(gccr(GCC_VOTE_2)) & (1u << 2 | 1u << 6)) == (1u << 2 | 1u << 6);
}
