"""Install the output taps in a disposable copy of the pinned measuring core."""
from pathlib import Path


def replace_once(source, anchor, addition):
    if source.count(anchor) != 1:
        raise ValueError(f"expected one occurrence of {anchor!r}")
    return source.replace(anchor, addition)


def fix_legacy_cpu_rounding(root):
    # An interpreted CTC1 can run in a branch delay slot of the old x86-64
    # recompiler. Its compiled FP operations use x87's control word. Updating
    # the core's saved mode alone leaves those instructions in the prior mode.
    cp = root / "src/device/r4300/mips_instructions.def"
    update = "        update_x86_rounding_mode(&r4300->cp1);"
    restore = """
#if defined(__x86_64__) && !defined(NEW_DYNAREC)
        if (r4300->emumode == EMUMODE_DYNAREC)
            __asm__ volatile ("fldcw %0" : : "m" (r4300->cp1.rounding_mode));
#endif"""
    cp.write_text(replace_once(cp.read_text(), update, update + restore))


def main(root):
    ai = root / "src/device/rcp/ai/ai_controller.c"
    vi = root / "src/device/rcp/vi/vi_controller.c"
    text = replace_once(ai.read_text(), "static uint32_t get_remaining_dma_length",
                        '#include "output.inc"\n\nstatic uint32_t get_remaining_dma_length')
    text = replace_once(text, "            fifo_push(ai);", "            av_enqueue(ai);\n            fifo_push(ai);")
    for amount, spaces in (("ai->last_read - *value", 12), ("ai->last_read", 8)):
        line = f"ai->iaout->push_samples(ai->aout, p + diff, {amount});"
        text = replace_once(text, line, f"av_consumed(ai->fifo[0].address, diff, {amount}, p + diff);\n" + " " * spaces + line)
    # 0x10023398 is the audio thread's AI_STATUS read (osAiGetStatus) before it queues a buffer, in the US test ROM
    # of the oracle build: the "poll" row of CPT1.
    text = replace_once(text, "        *value = ai->regs[reg];",
                        '        *value = ai->regs[reg];\n'
                        '        if (reg == AI_STATUS_REG && *r4300_pc(ai->mi->r4300) == 0x10023398)\n'
                        '            play_event("poll", 0);')
    text = replace_once(text, "    fifo_pop(ai);", '    play_event("retire", 0);\n    fifo_pop(ai);')
    original = "    /* allow main module to do things on VI event */"
    patched = replace_once(vi.read_text(), original, "    conker_av_vi();\n\n" + original)
    patched = replace_once(patched, "void vi_vertical_interrupt_event(", "extern void conker_av_vi(void);\n\nvoid vi_vertical_interrupt_event(")
    rsp = root / "src/device/rcp/rsp/rsp_core.c"
    body = replace_once(rsp.read_text(), "void do_SP_Task(struct rsp_core* sp)",
                        "extern void conker_clock_gfx_done(void);\nextern void conker_play_task_done(void);\n\nvoid do_SP_Task(struct rsp_core* sp)")
    gfx = "        sp->regs2[SP_PC_REG] |= save_pc;\n        new_frame();"
    audio = "        timed_section_end(TIMED_SECTION_AUDIO);\n#endif"
    body = replace_once(body, audio, audio + "\n        conker_play_task_done();")
    rsp.write_text(replace_once(body, gfx, "        conker_clock_gfx_done();\n" + gfx))
    ai.write_text(text)
    vi.write_text(patched)
    ai.with_name("playback.inc").write_bytes(Path(__file__).with_name("playback.inc").read_bytes())
    ai.with_name("output.inc").write_bytes(Path(__file__).with_name("output.inc").read_bytes())


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--guest-rounding", choices=("0", "1"), default="1")
    args = parser.parse_args()
    main(args.root)
    if args.guest_rounding == "1":
        fix_legacy_cpu_rounding(args.root)
