"""Apply the isolated observer inside an already copied 2.6.0 source tree."""

import argparse
from pathlib import Path


def before(text, anchor, insertion):
    if text.count(anchor) != 1:
        raise ValueError(f'expected one source anchor: {anchor!r}')
    return text.replace(anchor, insertion + anchor)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    src = args.source / 'src/device/r4300'
    recomp_path = src / 'recomp.c'
    dynarec_path = src / 'x86_64/dynarec.c'
    recomp = recomp_path.read_text()
    dynarec = dynarec_path.read_text()
    if 'q54_gen_observer' in recomp or 'q54_observer.inc' in dynarec:
        raise ValueError('source tree already contains observer')
    recomp = before(recomp, 'static void *malloc_exec(size_t size);',
                    '#if defined(__linux__) && defined(__x86_64__)\n'
                    'int q54_gen_observer(struct r4300_core* r4300);\n'
                    '#endif\n\n')
    start = recomp.index('void dynarec_recompile_block(')
    finish = recomp.index('void recompile_opcode(', start)
    block = recomp[start:finish]
    anchor = '        recomp_funcs[opcode](r4300);\n'
    block = before(block, anchor,
                   '#if defined(__linux__) && defined(__x86_64__)\n'
                   '        const int observer_entry = q54_gen_observer(r4300);\n'
                   '#endif\n')
    block = before(block, '\n        if (r4300->recomp.delay_slot_compiled)',
                   '#if defined(__linux__) && defined(__x86_64__)\n'
                   '        /* Some opcode generators move their entry past the callback. A branch\n'
                   '           to this instruction must run the observer as well. */\n'
                   '        if (observer_entry >= 0)\n'
                   '            block->block[i].local_addr = observer_entry;\n'
                   '#endif\n')
    recomp = recomp[:start] + block + recomp[finish:]
    dynarec = before(dynarec, '/* Dynarec control functions */',
                     '#if defined(__linux__) && defined(__x86_64__)\n'
                     '#include "q54_observer.inc"\n'
                     '#endif\n\n')
    recomp_path.write_text(recomp)
    dynarec_path.write_text(dynarec)
    (dynarec_path.parent / 'q54_observer.inc').write_bytes(Path(__file__).with_name('q54_observer.inc').read_bytes())


if __name__ == '__main__':
    main()
