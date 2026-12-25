// fetch - userland CPU detection for ELKS
//
// int cpu_detect(void);
//
// Returns the same values the kernel uses for arch_cpu (linuxmt/kernel.h):
//   0 8088   1 8086   2 V20   3 V30   4 80188   5 80186   6 80286   7 80386+
//
// The kernel doesn't export arch_cpu to userland, so we probe again here.

	.arch	i386
	.code16
	.text

	.global	cpu_detect
cpu_detect:
	push	%bp
	mov	%sp,%bp
	sub	$6,%sp			// room for SGDT result at -6(%bp)
	push	%es
	push	%di

	// 8086/V20/186 class CPUs push SP after decrementing it, 286+ before
	push	%sp
	pop	%ax
	cmp	%sp,%ax
	jne	pre286

	// 286 vs 386+: SGDT is unprivileged in both real and protected mode.
	// A 286 always stores FFh in the 6th byte, 386+ the base's high byte.
	sgdt	-6(%bp)
	mov	$6,%ax
	cmpb	$0xff,-1(%bp)
	je	done
	inc	%ax
	jmp	done

pre286:
	// NEC V20/V30 ignore the AAD operand and always multiply by 10
	mov	$0x0100,%ax
	.byte	0xd5,0x10		// aad $16
	mov	$2,%bx			// V20/V30
	cmp	$16,%al
	jne	bus
	// 8018x masks shift counts to 5 bits, 808x doesn't
	mov	$0xff,%al
	mov	$0x21,%cl
	shr	%cl,%al
	mov	$4,%bx			// 80188/80186
	jnz	bus
	xor	%bx,%bx			// 8088/8086

bus:
	// Prefetch queue length: 4 bytes on 8-bit bus parts (8088/V20/80188),
	// 6 bytes on 16-bit bus parts (8086/V30/80186). Overwrite the INC
	// below; if it was already prefetched it still executes.
	push	%cs
	pop	%es
	xor	%dx,%dx
	std
	mov	$q_end,%di
	mov	$0xfb,%al		// STI opcode
	mov	$3,%cx
	cli
	rep
	stosb
	cld
	nop
	nop
	nop
	inc	%dx
q_end:	sti
	// put the code back, text may be shared with another running instance
	movb	$0x90,%cs:q_end-2
	movb	$0x42,%cs:q_end-1	// inc %dx
	mov	%bx,%ax
	add	%dx,%ax

done:
	pop	%di
	pop	%es
	mov	%bp,%sp
	pop	%bp
	ret
