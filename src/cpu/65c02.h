// *******************************************************************************************
// *******************************************************************************************
//
//		File:		65C02.H
//		Date:		3rd September 2019
//		Purpose:	Additional functions for new 65C02 Opcodes.
//		Author:		Paul Robson (paul@robson.org.uk)
//
// *******************************************************************************************
// *******************************************************************************************

// *******************************************************************************************
//
//					Indirect without indexation.  (copied from indy)
//
// *******************************************************************************************


// *******************************************************************************************
//
//						(Absolute,Indexed) address mode for JMP
//
// *******************************************************************************************

static void ainx() { 		// absolute indexed branch
    uint16_t eahelp, eahelp2;
    eahelp = fetch_word(regs.pc, regs.k);
    // The 65C02 re-reads the low byte's address, the 65C816 the high byte's.
    pc_dummy(regs.is65c816 ? (uint16_t)(regs.pc + 1) : regs.pc);
    eahelp = (eahelp + regs.x) & 0xFFFF;
#if 0
    eahelp2 = (eahelp & 0xFF00) | ((eahelp + 1) & 0x00FF); //replicate 6502 page-boundary wraparound bug
#else
    eahelp2 = eahelp + 1; // the 65c02 doesn't have the bug
#endif
    ea = read_pair(eahelp, eahelp2, regs.k);
    regs.pc += 2;
}

// *******************************************************************************************
//
//								Store zero to memory.
//
// *******************************************************************************************

static void stz() {
    pay_for_wide_memory(1);
    putvalue(0, memory_16bit());
}

// *******************************************************************************************
//
//								Unconditional Branch
//
// *******************************************************************************************

static void bra() {
    oldpc = regs.pc;
    regs.pc += reladdr;
    const bool page_cycle = regs.e && (oldpc & 0xFF00) != (regs.pc & 0xFF00);
    if (page_cycle) clockticks6502++; //check if jump crossed a page boundary
    branch_dummy(oldpc, page_cycle);
}

// *******************************************************************************************
//
//									Push/Pull X and Y
//
// *******************************************************************************************

static void phx() {
    penaltyx = 1;

    if (index_16bit()) {
        push16(regs.x);
    } else {
        push8(regs.xl);
    }
}

static void plx() {
    penaltyx = 1;
    pull_dummy();

    if (index_16bit()) {
        regs.x = pull16();
        zerocalc(regs.x, 1);
        signcalc(regs.x, 1);
    } else {
        regs.xl = pull8();

        zerocalc(regs.xl, 0);
        signcalc(regs.xl, 0);
    }
}

static void phy() {
    penaltyx = 1;

    if (index_16bit()) {
        push16(regs.y);
    } else {
        push8(regs.yl);
    }
}

static void ply() {
    penaltyx = 1;
    pull_dummy();

    if (index_16bit()) {
        regs.y = pull16();
        zerocalc(regs.y, 1);
        signcalc(regs.y, 1);
    } else {
        regs.yl = pull8();

        zerocalc(regs.yl, 0);
        signcalc(regs.yl, 0);
    }
}

// *******************************************************************************************
//
//								TRB & TSB - Test and Change bits
//
// *******************************************************************************************

static void tsb() {
    pay_for_wide_memory(2);
    value = getvalue(memory_16bit()); 							// Read memory
    result = acc_for_mode() & value;                // calculate A & memory
    zerocalc(result, memory_16bit()); 								// Set Z flag from this.
    result = value | acc_for_mode(); 				// Write back value read, A bits are set.
    rmw_put_as(result, memory_16bit(), false);
}

static void trb() {
    pay_for_wide_memory(2);
    value = getvalue(memory_16bit()); 							// Read memory
    result = acc_for_mode() & value;  			// calculate A & memory
    zerocalc(result, memory_16bit()); 								// Set Z flag from this.
    result = value & (memory_16bit() ? regs.c ^ 0xFFFF : regs.a ^ 0xFF); 		    	// Write back value read, A bits are clear.
    rmw_put_as(result, memory_16bit(), false);
}

// *******************************************************************************************
//
//                                   Stop (Invoke Debugger)
//
// *******************************************************************************************

static void dbg() {
    stop6502(regs.pc - 1, regs.k);
}

// *******************************************************************************************
//
//                                     Wait for interrupt
//
// *******************************************************************************************

static void wai() {
	waiting = 1;
}

// *******************************************************************************************
//
//                                     BBR and BBS
//
// *******************************************************************************************
// BBR and BBS read the zero-page byte twice, then fetch the offset. A taken
// branch reads the next opcode's address, twice on a page crossing.
static bool bb_bit(uint16_t bitmask)
{
	const uint16_t v = getvalue(0);
	dummy6502((uint16_t)ea, 0, false, 0);
	reladdr = (uint16_t)fetch6502(regs.pc++, 0);
	if (reladdr & 0x80) reladdr |= 0xFF00;
	return (v & bitmask) != 0;
}

static void bb_branch(void)
{
	oldpc = regs.pc;
	regs.pc += reladdr;
	pc_dummy(oldpc);
	if ((oldpc & 0xFF00) != (regs.pc & 0xFF00)) { //check if jump crossed a page boundary
		clockticks6502 += 2;
		pc_dummy(oldpc);
	} else {
		clockticks6502++;
	}
}

static void bbr(uint16_t bitmask)
{
    if (warn_rockwell) rockwell_warning("BBR");
	if (!bb_bit(bitmask)) {
		bb_branch();
	}
}

static void bbr0() { bbr(0x01); }
static void bbr1() { bbr(0x02); }
static void bbr2() { bbr(0x04); }
static void bbr3() { bbr(0x08); }
static void bbr4() { bbr(0x10); }
static void bbr5() { bbr(0x20); }
static void bbr6() { bbr(0x40); }
static void bbr7() { bbr(0x80); }

static void bbs(uint16_t bitmask)
{
    if (warn_rockwell) rockwell_warning("BBS");
	if (bb_bit(bitmask)) {
		bb_branch();
	}
}

static void bbs0() { bbs(0x01); }
static void bbs1() { bbs(0x02); }
static void bbs2() { bbs(0x04); }
static void bbs3() { bbs(0x08); }
static void bbs4() { bbs(0x10); }
static void bbs5() { bbs(0x20); }
static void bbs6() { bbs(0x40); }
static void bbs7() { bbs(0x80); }

// *******************************************************************************************
//
//                                     SMB and RMB
//
// *******************************************************************************************

static void smb0() { if (warn_rockwell) rockwell_warning("SMB0"); rmw_put(getvalue(0) | 0x01, 0); }
static void smb1() { if (warn_rockwell) rockwell_warning("SMB1"); rmw_put(getvalue(0) | 0x02, 0); }
static void smb2() { if (warn_rockwell) rockwell_warning("SMB2"); rmw_put(getvalue(0) | 0x04, 0); }
static void smb3() { if (warn_rockwell) rockwell_warning("SMB3"); rmw_put(getvalue(0) | 0x08, 0); }
static void smb4() { if (warn_rockwell) rockwell_warning("SMB4"); rmw_put(getvalue(0) | 0x10, 0); }
static void smb5() { if (warn_rockwell) rockwell_warning("SMB5"); rmw_put(getvalue(0) | 0x20, 0); }
static void smb6() { if (warn_rockwell) rockwell_warning("SMB6"); rmw_put(getvalue(0) | 0x40, 0); }
static void smb7() { if (warn_rockwell) rockwell_warning("SMB7"); rmw_put(getvalue(0) | 0x80, 0); }

static void rmb0() { if (warn_rockwell) rockwell_warning("RMB0"); rmw_put(getvalue(0) & ~0x01, 0); }
static void rmb1() { if (warn_rockwell) rockwell_warning("RMB1"); rmw_put(getvalue(0) & ~0x02, 0); }
static void rmb2() { if (warn_rockwell) rockwell_warning("RMB2"); rmw_put(getvalue(0) & ~0x04, 0); }
static void rmb3() { if (warn_rockwell) rockwell_warning("RMB3"); rmw_put(getvalue(0) & ~0x08, 0); }
static void rmb4() { if (warn_rockwell) rockwell_warning("RMB4"); rmw_put(getvalue(0) & ~0x10, 0); }
static void rmb5() { if (warn_rockwell) rockwell_warning("RMB5"); rmw_put(getvalue(0) & ~0x20, 0); }
static void rmb6() { if (warn_rockwell) rockwell_warning("RMB6"); rmw_put(getvalue(0) & ~0x40, 0); }
static void rmb7() { if (warn_rockwell) rockwell_warning("RMB7"); rmw_put(getvalue(0) & ~0x80, 0); }
