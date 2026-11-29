
/* ---- tools/dyntrace runtime (added to a copy of the tree for a test build; never committed into src/) ----
 * dyn_hit(id, arg, flags): called first thing in an instrumented function. It finds the caller of that
 * function and tail-calls dyn_record(id, arg, flags, caller). The instrumented function is IDO code:
 * its prologue is `addiu sp, sp, -N` and then `sw ra, M(sp)` before its first call. dyn_hit keeps sp, so
 * it scans back from its own return address for that `sw ra` and loads the saved return address.
 * The caller address is the return address minus 8 (the jal). 0 if no `sw ra` is found.
 */
.section .text, "ax"
.set noreorder
.set noat
glabel dyn_hit
    addiu   $t1, $ra, -8
    addiu   $t3, $zero, 64
    lui     $t5, 0xAFBF
    lui     $t6, 0x27BD
    lui     $t7, 0xFFFF
.Ldyn_scan:
    addiu   $t1, $t1, -4
    lw      $t2, 0($t1)
    and     $t4, $t2, $t7
    beq     $t4, $t5, .Ldyn_found
    nop
    beq     $t4, $t6, .Ldyn_none
    nop
    addiu   $t3, $t3, -1
    bnez    $t3, .Ldyn_scan
    nop
.Ldyn_none:
    j       dyn_record
    or      $a3, $zero, $zero
.Ldyn_found:
    andi    $t2, $t2, 0xFFFF
    addu    $t2, $t2, $sp
    lw      $a3, 0($t2)
    j       dyn_record
    addiu   $a3, $a3, -8

/* dyn_caller(): the return address (minus 8, the jal) of the function that calls dyn_caller, for probes in
 * the middle of a body (probe files: "dyn_caller()" as an expression). It scans back from its own return address
 * for the function's `sw ra, M(sp)` and stops at the prologue's `addiu sp, sp, -N`. sp is still the function's
 * frame (dyn_caller allocates none). 0 when the function saves no ra (a leaf) or the scan runs out. */
glabel dyn_caller
    addiu   $t1, $ra, -8
    addiu   $t3, $zero, 4096
    lui     $t5, 0xAFBF
    lui     $t6, 0x27BD
    lui     $t7, 0xFFFF
.Ldyn_cscan:
    addiu   $t1, $t1, -4
    lw      $t2, 0($t1)
    and     $t4, $t2, $t7
    beq     $t4, $t5, .Ldyn_cfound
    nop
    bne     $t4, $t6, .Ldyn_cnext
    andi    $t8, $t2, 0x8000
    bnez    $t8, .Ldyn_cnone
    nop
.Ldyn_cnext:
    addiu   $t3, $t3, -1
    bnez    $t3, .Ldyn_cscan
    nop
.Ldyn_cnone:
    jr      $ra
    or      $v0, $zero, $zero
.Ldyn_cfound:
    andi    $t2, $t2, 0xFFFF
    addu    $t2, $t2, $sp
    lw      $v0, 0($t2)
    jr      $ra
    addiu   $v0, $v0, -8
.set at
.set reorder
