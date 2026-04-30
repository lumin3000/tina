/*
	Copyright (c) 2021 Scott Lembcke

	Permission is hereby granted, free of charge, to any person obtaining a copy
	of this software and associated documentation files (the "Software"), to deal
	in the Software without restriction, including without limitation the rights
	to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
	copies of the Software, and to permit persons to whom the Software is
	furnished to do so, subject to the following conditions:

	The above copyright notice and this permission notice shall be included in all
	copies or substantial portions of the Software.

	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
	IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
	FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
	AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
	LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
	OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
	SOFTWARE.
*/

#ifndef TINA_H
#define TINA_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Coroutine type.
typedef struct tina tina;

// Coroutine body function prototype.
// 'value' will be the value passed to the initial call to tina_resume() that starts the coroutine.
// The return value will be returned from the final tina_resume() call.
typedef void* tina_func(tina* coro, void* value);

struct tina {
	// Body function used by the coroutine. (readonly)
	tina_func* body;
	// User defined context pointer passed to tina_init(). (optional)
	void* user_data;
	// User defined name. (optional)
	const char* name;
	// Pointer to the coroutine's memory buffer. (readonly)
	void* buffer;
	// Size of the buffer. (readonly)
	size_t size;
	// Has the coroutine's body function exited? (readonly)
	bool completed;
	
	// Private:
	tina* _caller;
	void* _stack_pointer;
	// Stack canary values at the start and end of the buffer.
	const uint32_t* _canary_end;
	uint32_t _canary;
};

// Initialize a coroutine into a memory buffer.
// If 'buffer' is NULL, it will malloc() one for you, but you must call free(tina.buffer) yourself when done with it.
// 'body' is the function that will run inside of the coroutine, and 'user_data' will be stored in tina.user_data.
// The initialized coroutine will not be started until the first time you call 'tina_resume()' or 'tina_swap()'.
tina* tina_init(void* buffer, size_t size, tina_func* body, void* user_data);

// Assymmetric coroutines are simpler to use because they act similar to regular functions. The difference is
// when returning (yielding) from an assymetric coroutine, it returns to where it was called (resumed) from,
// but the next time it's resumed again, it starts where it left off instead of starting at the beginning.
// Since tina coroutines have their own stacks, you call functions from a coroutine, and even yield from a function.

// Resume running an assymmetric coroutine, passing a value to the coroutine.
void* tina_resume(tina* coro, void* value);
// Yield an assymmetric coroutine back to it's caller, and pass back a value.
void* tina_yield(tina* coro, void* value);

// Symmetric coroutines (sometimes called fibers) are slightly more flexible, but also slightly more complicated.
// You can transfer control between any two symmetric coroutines at any time, and there is no caller/callee relationship.
// To switch between symmetric coroutines, you need to pass the current ('from') and next ('to') coroutines to 'tina_swap()'.
// To make a symmetric coroutine for an existing thread you need to copy TINA_EMPTY to hold it's execution context.
// It is an error for the body functions of symmetric coroutines to return. Lastly, it is NOT recommended (although possible)
// to mix symmetric and assymetric coroutines together. Consider it to be undefined behavior.
// See extras/examples/symmetric.c for more info.

// A prototype for an empty symmetric coroutine. Copy this to initialize an empty coroutine that doesn't reference a new stack.
// You only need this if you are using symmetric coroutines via 'tina_swap()'.
extern const tina TINA_EMPTY;

// Swap between two symmetric coroutines, passing a value between them.
void* tina_swap(tina* from, tina* to, void* value);

// Optional cleanup hook for backends that hold per-coro JS-side resources
// (currently: the wasm/JSPI backend's mailbox map). Call it after the
// coroutine has completed, before freeing the buffer. On all native backends
// this is a no-op.
void tina_finalize(tina* coro);

#ifdef TINA_IMPLEMENTATION

#define TINA_ABI_aarch32 (__ARM_EABI__ && __GNUC__)
#define TINA_ABI_aarch64 (__aarch64__ && __GNUC__)
#define TINA_ABI_i386 ((__i386__ && __GNUC__) || (_M_IX86 && _MSC_VER))
#define TINA_ABI_SysV_AMD64 (__amd64__ && __GNUC__ && (__unix__ || __APPLE__ || __HAIKU__))
#define TINA_ABI_WIN64 ((__WIN64__ && __GNUC__) || (_M_AMD64 && _MSC_VER))
#define TINA_ABI_riscv64gc (__riscv && __riscv_xlen == 64 && __riscv_flen == 64)
// 沒有浮點擴充 (純RV32I)
#define TINA_ABI_riscv32i (__riscv && __riscv_xlen == 32 && !__riscv_flen)
// 單精度浮點 (RV32F)
#define TINA_ABI_riscv32f (__riscv && __riscv_xlen == 32 && __riscv_flen == 32)
// 雙精度浮點 (RV32D)
#define TINA_ABI_riscv32d (__riscv && __riscv_xlen == 32 && __riscv_flen == 64)
// wasm via emscripten — uses emscripten_fiber API instead of asm SP swap
#define TINA_ABI_wasm (__EMSCRIPTEN__)

#ifndef TINA_NO_CRT
	#include <stdlib.h>
	#ifndef _TINA_ASSERT
		#include <stdio.h>
		#define _TINA_ASSERT(_COND_, _MESSAGE_) { if(!(_COND_)){fprintf(stderr, _MESSAGE_"\n"); abort();} }
	#endif
#else
	#define _TINA_ASSERT(_COND_, _MESSAGE_)
#endif

#ifndef TINA_WARN_STACK_SIZE
	#define TINA_WARN_STACK_SIZE 64*1024
#endif

#if _MSC_VER
	// Negation of unsigned integers is well defined. Warning is not helpful.
	#pragma warning(disable: 4146)
#endif

// Alignment to use for all types. (MSVC doesn't provide stdalign.h -_-)
#define _TINA_MAX_ALIGN ((size_t)16)

const tina TINA_EMPTY = {
	.body = NULL, .user_data = NULL, .name = "TINA_EMPTY",
	.buffer = NULL, .size = 0, .completed = false,
	._caller = NULL, ._stack_pointer = NULL,
	._canary_end = &TINA_EMPTY._canary, ._canary = 0x54494E41ul,
};

// Symbols for the assembly functions.
// These are either defined as inline assembly (GCC/Clang) of binary blobs (MSVC).
#if __WIN64__ || _WIN64
	extern const uint64_t _tina_swap[];
	extern const uint64_t _tina_init_stack[];
#else
	// Avoid the MSVC hack unless necessary!
	extern void* _tina_swap(void** sp_from, void** sp_to, void* value);
	extern tina* _tina_init_stack(tina* coro, void** sp_from, void* sp_to);
#endif

tina* tina_init(void* buffer, size_t size, tina_func* body, void* user_data){
	_TINA_ASSERT(size >= TINA_WARN_STACK_SIZE, "Tina Warning: Small stacks tend to not work on modern OSes. (Feel free to disable this if you have your reasons)");
#ifndef TINA_NO_CRT
	if(buffer == NULL) buffer = malloc(size);
#endif
	
	// Make sure 'buffer' is properly aligned.
	uintptr_t aligned = -(-(uintptr_t)buffer & -_TINA_MAX_ALIGN);
	size -= aligned - (uintptr_t)buffer;
	// Find the stack end, saving room for the canary value.
	void* stack_end = (uint8_t*)buffer + size - sizeof(TINA_EMPTY._canary);
	*(uint32_t*)stack_end = TINA_EMPTY._canary;
	
	tina* coro = (tina*)aligned;
	tina coro_value = {
		.body = body, .user_data = user_data, .name = "<no name>",
		.buffer = buffer, .size = size, .completed = false,
		._caller = NULL, ._stack_pointer = NULL,
		._canary_end = (uint32_t*)stack_end,
		._canary = TINA_EMPTY._canary,
	};
	(*coro) = coro_value;
	
	// Empty coroutine for the init function to use for a return location.
	tina dummy = TINA_EMPTY;
	coro->_caller = &dummy;

	typedef tina* init_func(tina* coro, void** sp_loc, void* sp);
	return ((init_func*)(void*)_tina_init_stack)(coro, &dummy._stack_pointer, stack_end);
}

// Must declare as non-static to make it visible to the asm below.
void _tina_start(tina* coro);

void _tina_start(tina* coro){
	// Yield back to the _tina_init_stack() call, and return the coroutine.
	void* value = tina_yield(coro, coro);
	// Call the body function with the first value.
	value = coro->body(coro, value);
	// body() has exited, and the coroutine is completed.
	coro->completed = true;
	// Yield the final return value back to the calling thread.
	_TINA_ASSERT(coro->_caller, "Tina Error: You must not return from a symmetric coroutine body function.");
	tina_yield(coro, value);
	
	_TINA_ASSERT(false, "Tina Error: You cannot resume a coroutine after it has finished.");
#ifndef TINA_NO_CRT
	abort(); // Crash predictably if assertions are disabled.
#endif
}

void* tina_swap(tina* from, tina* to, void* value){
	_TINA_ASSERT(from->_canary == TINA_EMPTY._canary, "Tina Error: Bad canary value. Coroutine has likely had a stack overflow.");
	_TINA_ASSERT(*from->_canary_end == TINA_EMPTY._canary, "Tina Error: Bad canary value. Coroutine has likely had a stack underflow.");
	typedef void* swap(void** sp_from, void** sp_to, void* value);
	return ((swap*)(void*)_tina_swap)(&from->_stack_pointer, &to->_stack_pointer, value);
}

void* tina_resume(tina* coro, void* value){
	_TINA_ASSERT(!coro->_caller, "Tina Error: tina_resume() called on a coroutine that hasn't yielded yet.");
	tina this_fiber = TINA_EMPTY;
	coro->_caller = &this_fiber;
	return tina_swap(&this_fiber, coro, value);
}

void* tina_yield(tina* coro, void* value){
	_TINA_ASSERT(coro->_caller, "Tina Error: tina_yield() called on a coroutine that wasn't resumed.");
	tina* caller = coro->_caller;
	coro->_caller = NULL;
	return tina_swap(coro, caller, value);
}

// Default implementation of tina_finalize is a no-op. The wasm backend
// overrides this further down (see TINA_ABI_wasm block).
#if !TINA_ABI_wasm
void tina_finalize(tina* coro) { (void)coro; }
#endif

#if __APPLE__ || __WIN32__
	#define _TINA_SYMBOL(sym) "_"#sym
#else
	#define _TINA_SYMBOL(sym) #sym
#endif

#if TINA_ABI_aarch32
	// TODO: Is this an appropriate macro check for a 32 bit ARM ABI?
	// TODO: Only tested on RPi3.
	
	// Since the 32 bit ARM version is by far the shortest, I'll document this one.
	// The other variations are basically the same structurally.
	
	// _tina_init_stack() sets up the stack and initial execution of the coroutine.
	asm("_tina_init_stack:");
	// First things first, save the registers protected by the ABI
	asm("  push {r4-r11, lr}");
	asm("  vpush {q4-q7}");
	// Now store the stack pointer in the couroutine.
	// _tina_start() will call tina_yield() to restore the stack and registers later.
	asm("  str sp, [r1]");
	// Align the stack top to 16 bytes as requested by the ABI and set it to the stack pointer.
	asm("  and r2, r2, #-16");
	asm("  mov sp, r2");
	// Finally, tail call into _tina_start().
	// By setting the caller to null, debuggers will show _tina_start() as a base stack frame.
	asm("  mov lr, #0");
	asm("  b _tina_start");
	
	// https://static.docs.arm.com/ihi0042/g/aapcs32.pdf
	// _tina_swap() is responsible for swapping out the registers and stack pointer.
	asm("_tina_swap:");
	// Like above, save the ABI protected registers and save the stack pointer.
	asm("  push {r4-r11, lr}");
	asm("  vpush {q4-q7}");
	// Save stack pointer for the old coroutine, and load the new one.
	asm("  str sp, [r0]");
	asm("  ldr sp, [r1]");
	// Restore the new coroutine's protected registers.
	asm("  vpop {q4-q7}");
	asm("  pop {r4-r11, lr}");
	// Move the 'value' parameter to the return value register.
	asm("  mov r0, r2");
	// And perform a normal return instruction.
	// This will return from tina_yield() in the new coroutine.
	asm("  bx lr");
#elif TINA_ABI_riscv64gc
	// 64bit riscv w/ 64 bit floats
	// push s0-s11, fs0-fs11
	asm("_tina_init_stack:");
	asm("  addi sp, sp, -0xD0");
	asm("  sd  sp, (a1)");
	asm("  sd  ra,   0xC8(sp)");
	asm("  sd  s0,   0xC0(sp)");
	asm("  sd  s1,   0xB8(sp)");
	asm("  sd  s2,   0xB0(sp)");
	asm("  sd  s3,   0xA8(sp)");
	asm("  sd  s4,   0xA0(sp)");
	asm("  sd  s5,   0x98(sp)");
	asm("  sd  s6,   0x90(sp)");
	asm("  sd  s7,   0x88(sp)");
	asm("  sd  s8,   0x80(sp)");
	asm("  sd  s9,   0x78(sp)");
	asm("  sd  s10,  0x70(sp)");
	asm("  sd  s11,  0x68(sp)");
	asm("  fsd fs0,  0x60(sp)");
	asm("  fsd fs1,  0x58(sp)");
	asm("  fsd fs2,  0x50(sp)");
	asm("  fsd fs3,  0x48(sp)");
	asm("  fsd fs4,  0x40(sp)");
	asm("  fsd fs5,  0x38(sp)");
	asm("  fsd fs6,  0x30(sp)");
	asm("  fsd fs7,  0x28(sp)");
	asm("  fsd fs8,  0x20(sp)");
	asm("  fsd fs9,  0x18(sp)");
	asm("  fsd fs10, 0x10(sp)");
	asm("  fsd fs11, 0x08(sp)");
	asm("  andi a2, a2, ~0xF");
	asm("  mv sp, a2");
	asm("  mv ra, x0");
	asm("  tail _tina_start");
	
	asm("_tina_swap:");
	asm("  addi sp, sp, -0xD0");
	asm("  sd sp, (a0)");
	asm("  sd  ra,   0xC8(sp)");
	asm("  sd  s0,   0xC0(sp)");
	asm("  sd  s1,   0xB8(sp)");
	asm("  sd  s2,   0xB0(sp)");
	asm("  sd  s3,   0xA8(sp)");
	asm("  sd  s4,   0xA0(sp)");
	asm("  sd  s5,   0x98(sp)");
	asm("  sd  s6,   0x90(sp)");
	asm("  sd  s7,   0x88(sp)");
	asm("  sd  s8,   0x80(sp)");
	asm("  sd  s9,   0x78(sp)");
	asm("  sd  s10,  0x70(sp)");
	asm("  sd  s11,  0x68(sp)");
	asm("  fsd fs0,  0x60(sp)");
	asm("  fsd fs1,  0x58(sp)");
	asm("  fsd fs2,  0x50(sp)");
	asm("  fsd fs3,  0x48(sp)");
	asm("  fsd fs4,  0x40(sp)");
	asm("  fsd fs5,  0x38(sp)");
	asm("  fsd fs6,  0x30(sp)");
	asm("  fsd fs7,  0x28(sp)");
	asm("  fsd fs8,  0x20(sp)");
	asm("  fsd fs9,  0x18(sp)");
	asm("  fsd fs10, 0x10(sp)");
	asm("  fsd fs11, 0x08(sp)");

	asm("  ld sp, (a1)");
	asm("  ld  ra,   0xC8(sp)");
	asm("  ld  s0,   0xC0(sp)");
	asm("  ld  s1,   0xB8(sp)");
	asm("  ld  s2,   0xB0(sp)");
	asm("  ld  s3,   0xA8(sp)");
	asm("  ld  s4,   0xA0(sp)");
	asm("  ld  s5,   0x98(sp)");
	asm("  ld  s6,   0x90(sp)");
	asm("  ld  s7,   0x88(sp)");
	asm("  ld  s8,   0x80(sp)");
	asm("  ld  s9,   0x78(sp)");
	asm("  ld  s10,  0x70(sp)");
	asm("  ld  s11,  0x68(sp)");
	asm("  fld fs0,  0x60(sp)");
	asm("  fld fs1,  0x58(sp)");
	asm("  fld fs2,  0x50(sp)");
	asm("  fld fs3,  0x48(sp)");
	asm("  fld fs4,  0x40(sp)");
	asm("  fld fs5,  0x38(sp)");
	asm("  fld fs6,  0x30(sp)");
	asm("  fld fs7,  0x28(sp)");
	asm("  fld fs8,  0x20(sp)");
	asm("  fld fs9,  0x18(sp)");
	asm("  fld fs10, 0x10(sp)");
	asm("  fld fs11, 0x08(sp)");
	asm("  addi sp, sp, 0xD0");
	asm("  mv a0, a2");
	asm("  ret");
#elif TINA_ABI_aarch64
	asm(_TINA_SYMBOL(_tina_init_stack:));
	asm("  sub sp, sp, 0xA0");
	asm("  stp x19, x20, [sp, 0x00]");
	asm("  stp x21, x22, [sp, 0x10]");
	asm("  stp x23, x24, [sp, 0x20]");
	asm("  stp x25, x26, [sp, 0x30]");
	asm("  stp x27, x28, [sp, 0x40]");
	asm("  stp x29, x30, [sp, 0x50]");
	asm("  stp d8 , d9 , [sp, 0x60]");
	asm("  stp d10, d11, [sp, 0x70]");
	asm("  stp d12, d13, [sp, 0x80]");
	asm("  stp d14, d15, [sp, 0x90]");
	asm("  mov x3, sp");
	asm("  str x3, [x1]");
	asm("  and x2, x2, #-16");
	asm("  mov sp, x2");
	asm("  mov lr, #0");
	asm("  b " _TINA_SYMBOL(_tina_start));

	asm(_TINA_SYMBOL(_tina_swap:));
	asm("  sub sp, sp, 0xA0");
	asm("  stp x19, x20, [sp, 0x00]");
	asm("  stp x21, x22, [sp, 0x10]");
	asm("  stp x23, x24, [sp, 0x20]");
	asm("  stp x25, x26, [sp, 0x30]");
	asm("  stp x27, x28, [sp, 0x40]");
	asm("  stp x29, x30, [sp, 0x50]");
	asm("  stp d8 , d9 , [sp, 0x60]");
	asm("  stp d10, d11, [sp, 0x70]");
	asm("  stp d12, d13, [sp, 0x80]");
	asm("  stp d14, d15, [sp, 0x90]");
	asm("  mov x3, sp");
	asm("  str x3, [x0]");
	asm("  ldr x3, [x1]");
	asm("  mov sp, x3");
	asm("  ldp x19, x20, [sp, 0x00]");
	asm("  ldp x21, x22, [sp, 0x10]");
	asm("  ldp x23, x24, [sp, 0x20]");
	asm("  ldp x25, x26, [sp, 0x30]");
	asm("  ldp x27, x28, [sp, 0x40]");
	asm("  ldp x29, x30, [sp, 0x50]");
	asm("  ldp d8 , d9 , [sp, 0x60]");
	asm("  ldp d10, d11, [sp, 0x70]");
	asm("  ldp d12, d13, [sp, 0x80]");
	asm("  ldp d14, d15, [sp, 0x90]");
	asm("  add sp, sp, 0xA0");
	asm("  mov x0, x2");
	asm("  ret");
#elif TINA_ABI_i386
	#if __GNUC__
		asm(".intel_syntax noprefix");
		#define TINA_I386ASM(...) asm(#__VA_ARGS__)
		asm(_TINA_SYMBOL(_tina_init_stack:));
	#elif _MSC_VER
		#define TINA_I386ASM(...) __asm __VA_ARGS__
		__declspec(naked) tina* _tina_init_stack(tina* coro, tina_func* body, void** sp_loc, void* sp){
	#else
		#error Unknown/untested compiler for i386. 
	#endif
		TINA_I386ASM(mov eax, [esp + 0x04]); // coro
		TINA_I386ASM(mov ecx, [esp + 0x08]); // sp_loc
		TINA_I386ASM(mov edx, [esp + 0x0c]); // sp
		TINA_I386ASM(push ebp);
		TINA_I386ASM(push ebx);
		TINA_I386ASM(push esi);
		TINA_I386ASM(push edi);
		TINA_I386ASM(mov [ecx], esp);
		TINA_I386ASM(and edx, -16);
		TINA_I386ASM(mov esp, edx);
		TINA_I386ASM(push eax); // push argument
		TINA_I386ASM(push 0); // push empty retaddr
		TINA_I386ASM(jmp _tina_start);
	#if __GNUC__
	#elif _MSC_VER
		}
	#endif

	#if __GNUC__
		asm(_TINA_SYMBOL(_tina_swap:));
	#elif _MSC_VER
		__declspec(naked) void* _tina_swap(void** sp_from, void** sp_to, void* value){
	#endif
		TINA_I386ASM(mov eax, [esp + 0x0C]); // retval
		TINA_I386ASM(mov ecx, [esp + 0x04]); // sp_from
		TINA_I386ASM(mov edx, [esp + 0x08]); // sp_to
		TINA_I386ASM(push ebp);
		TINA_I386ASM(push ebx);
		TINA_I386ASM(push esi);
		TINA_I386ASM(push edi);
		TINA_I386ASM(mov [ecx], esp);
		TINA_I386ASM(mov esp, [edx]);
		TINA_I386ASM(pop edi);
		TINA_I386ASM(pop esi);
		TINA_I386ASM(pop ebx);
		TINA_I386ASM(pop ebp);
		TINA_I386ASM(ret);
	#if __GNUC__
		asm(".att_syntax");
	#elif _MSC_VER
		}
	#endif
#elif TINA_ABI_SysV_AMD64
	asm(".intel_syntax noprefix");
	
	asm(_TINA_SYMBOL(_tina_init_stack:));
	asm("  push rbp");
	asm("  push rbx");
	asm("  push r12");
	asm("  push r13");
	asm("  push r14");
	asm("  push r15");
	asm("  mov [rsi], rsp"); // rsi = arg1
	asm("  and rdx, -16"); // rdx = arg2
	asm("  mov rsp, rdx");
	asm("  push 0");
	asm("  jmp " _TINA_SYMBOL(_tina_start));
	
	// https://software.intel.com/sites/default/files/article/402129/mpx-linux64-abi.pdf
	asm(_TINA_SYMBOL(_tina_swap:));
	asm("  push rbp");
	asm("  push rbx");
	asm("  push r12");
	asm("  push r13");
	asm("  push r14");
	asm("  push r15");
	asm("  mov [rdi], rsp"); // rdri = arg0
	asm("  mov rsp, [rsi]"); // rsi = arg1
	asm("  pop r15");
	asm("  pop r14");
	asm("  pop r13");
	asm("  pop r12");
	asm("  pop rbx");
	asm("  pop rbp");
	asm("  mov rax, rdx"); // rax = ret, rdx = arg2
	asm("  ret");
	
	asm(".att_syntax");
#elif TINA_ABI_WIN64
	// MSVC doesn't allow inline assembly, assemble to binary blob then.
	
	#if __GNUC__
		#define TINA_SECTION_ATTRIBUTE __attribute__((section(".text#")))
	#elif _MSC_VER
		#pragma section(".text")
		#define TINA_SECTION_ATTRIBUTE __declspec(allocate(".text"))
	#else
		#error Unknown/untested compiler for Win64. 
	#endif
	
	// Assembled and dumped from win64-init.S
	TINA_SECTION_ATTRIBUTE
	const uint64_t _tina_init_stack[] = {
		0x5541544157565355, 0x2534ff6557415641,
		0x2534ff6500000008, 0x2534ff6500000010,
		0xa0ec814800001478, 0x9024b4290f000000,
		0x8024bc290f000000, 0x2444290f44000000,
		0x4460244c290f4470, 0x290f44502454290f,
		0x2464290f4440245c, 0x4420246c290f4430,
		0x290f44102474290f, 0xe08349228948243c,
		0x0c894865c4894cf0, 0x8948650000147825,
		0x4c6500000010250c, 0x6a00000008250489,
		0xb8489020ec834800, (uint64_t)_tina_start,
		0x909090909090e0ff, 0x9090909090909090,
	};

	// Assembled and dumped from win64-swap.S
	TINA_SECTION_ATTRIBUTE
	const uint64_t _tina_swap[] = {
		0x5541544157565355, 0x2534ff6557415641,
		0x2534ff6500000008, 0x2534ff6500000010,
		0xa0ec814800001478, 0x9024b4290f000000,
		0x8024bc290f000000, 0x2444290f44000000,
		0x4460244c290f4470, 0x290f44502454290f,
		0x2464290f4440245c, 0x4420246c290f4430,
		0x290f44102474290f, 0x228b48218948243c,
		0x0000009024b4280f, 0x0000008024bc280f,
		0x0f44702444280f44, 0x54280f4460244c28,
		0x40245c280f445024, 0x0f44302464280f44,
		0x74280f4420246c28, 0x48243c280f441024,
		0x8f65000000a0c481, 0x8f65000014782504,
		0x8f65000000102504, 0x5f41000000082504,
		0x5e5f5c415d415e41, 0x9090c3c0894c5d5b,
	};

// RV32 variants provided by https://github.com/28530367, thanks!
#elif TINA_ABI_riscv32d
	// 32-bit CPU + Double-Precision FPU (RV32D)
	asm("_tina_init_stack:");
	asm("  addi sp, sp, -0x9C");         // Allocate stack space
	asm("  sw  sp, (a1)");               // Save stack pointer

	// Save general-purpose registers (ra, s0-s11)
	asm("  sw  ra,   0x98(sp)");         // Save return address
	asm("  sw  s0,   0x94(sp)");         // Save s0
	asm("  sw  s1,   0x90(sp)");         // Save s1
	asm("  sw  s2,   0x8C(sp)");         // Save s2
	asm("  sw  s3,   0x88(sp)");         // Save s3
	asm("  sw  s4,   0x84(sp)");         // Save s4
	asm("  sw  s5,   0x80(sp)");         // Save s5
	asm("  sw  s6,   0x7C(sp)");         // Save s6
	asm("  sw  s7,   0x78(sp)");         // Save s7
	asm("  sw  s8,   0x74(sp)");         // Save s8
	asm("  sw  s9,   0x70(sp)");         // Save s9
	asm("  sw  s10,  0x6C(sp)");         // Save s10
	asm("  sw  s11,  0x68(sp)");         // Save s11

	// Save double-precision floating-point registers (fs0-fs11)
	asm("  fsd fs0,  0x60(sp)");         // Save fs0
	asm("  fsd fs1,  0x58(sp)");         // Save fs1
	asm("  fsd fs2,  0x50(sp)");         // Save fs2
	asm("  fsd fs3,  0x48(sp)");         // Save fs3
	asm("  fsd fs4,  0x40(sp)");         // Save fs4
	asm("  fsd fs5,  0x38(sp)");         // Save fs5
	asm("  fsd fs6,  0x30(sp)");         // Save fs6
	asm("  fsd fs7,  0x28(sp)");         // Save fs7
	asm("  fsd fs8,  0x20(sp)");         // Save fs8
	asm("  fsd fs9,  0x18(sp)");         // Save fs9
	asm("  fsd fs10, 0x10(sp)");         // Save fs10
	asm("  fsd fs11, 0x08(sp)");         // Save fs11

	asm("  andi a2, a2, ~0xF");          // Align stack
	asm("  mv sp, a2");                  // Set stack pointer
	asm("  mv ra, x0");                  // Clear return address
	asm("  tail _tina_start");           // Jump to coroutine start

	asm("_tina_swap:");
	asm("  addi sp, sp, -0x9C");         // Allocate stack space
	asm("  sw sp, (a0)");                // Save stack pointer

	// Save general-purpose registers
	asm("  sw  ra,   0x98(sp)");
	asm("  sw  s0,   0x94(sp)");
	asm("  sw  s1,   0x90(sp)");
	asm("  sw  s2,   0x8C(sp)");
	asm("  sw  s3,   0x88(sp)");
	asm("  sw  s4,   0x84(sp)");
	asm("  sw  s5,   0x80(sp)");
	asm("  sw  s6,   0x7C(sp)");
	asm("  sw  s7,   0x78(sp)");
	asm("  sw  s8,   0x74(sp)");
	asm("  sw  s9,   0x70(sp)");
	asm("  sw  s10,  0x6C(sp)");
	asm("  sw  s11,  0x68(sp)");

	// Save double-precision floating-point registers
	asm("  fsd fs0,  0x60(sp)");
	asm("  fsd fs1,  0x58(sp)");
	asm("  fsd fs2,  0x50(sp)");
	asm("  fsd fs3,  0x48(sp)");
	asm("  fsd fs4,  0x40(sp)");
	asm("  fsd fs5,  0x38(sp)");
	asm("  fsd fs6,  0x30(sp)");
	asm("  fsd fs7,  0x28(sp)");
	asm("  fsd fs8,  0x20(sp)");
	asm("  fsd fs9,  0x18(sp)");
	asm("  fsd fs10, 0x10(sp)");
	asm("  fsd fs11, 0x08(sp)");

	asm("  lw sp, (a1)");                // Restore stack pointer

	// Restore general-purpose registers
	asm("  lw  ra,   0x98(sp)");
	asm("  lw  s0,   0x94(sp)");
	asm("  lw  s1,   0x90(sp)");
	asm("  lw  s2,   0x8C(sp)");
	asm("  lw  s3,   0x88(sp)");
	asm("  lw  s4,   0x84(sp)");
	asm("  lw  s5,   0x80(sp)");
	asm("  lw  s6,   0x7C(sp)");
	asm("  lw  s7,   0x78(sp)");
	asm("  lw  s8,   0x74(sp)");
	asm("  lw  s9,   0x70(sp)");
	asm("  lw  s10,  0x6C(sp)");
	asm("  lw  s11,  0x68(sp)");

	// Restore double-precision floating-point registers
	asm("  fld fs0,  0x60(sp)");
	asm("  fld fs1,  0x58(sp)");
	asm("  fld fs2,  0x50(sp)");
	asm("  fld fs3,  0x48(sp)");
	asm("  fld fs4,  0x40(sp)");
	asm("  fld fs5,  0x38(sp)");
	asm("  fld fs6,  0x30(sp)");
	asm("  fld fs7,  0x28(sp)");
	asm("  fld fs8,  0x20(sp)");
	asm("  fld fs9,  0x18(sp)");
	asm("  fld fs10, 0x10(sp)");
	asm("  fld fs11, 0x08(sp)");

	asm("  addi sp, sp, 0x9C");          // Deallocate stack space
	asm("  mv a0, a2");                  // Set return value
	asm("  ret");                        // Return to caller

#elif TINA_ABI_riscv32f
	// 32-bit CPU + Single-Precision FPU (RV32F)
	asm("_tina_init_stack:");
	asm("  addi sp, sp, -0x68");       // Allocate stack space
	asm("  sw  sp, (a1)");            // Save stack pointer

	// Save general-purpose registers (ra, s0-s11)
	asm("  sw   ra,   0x64(sp)");   
	asm("  sw   s0,   0x60(sp)");    
	asm("  sw   s1,   0x5C(sp)");  
	asm("  sw   s2,   0x58(sp)");     
	asm("  sw   s3,   0x54(sp)");   
	asm("  sw   s4,   0x50(sp)");    
	asm("  sw   s5,   0x4C(sp)");     
	asm("  sw   s6,   0x48(sp)");   
	asm("  sw   s7,   0x44(sp)");    
	asm("  sw   s8,   0x40(sp)");  
	asm("  sw   s9,   0x3C(sp)");     
	asm("  sw   s10,  0x38(sp)");    
	asm("  sw   s11,  0x34(sp)");    

	// Save single-precision floating-point registers (fs0-fs11)
	asm("  fsw  fs0,  0x30(sp)");
	asm("  fsw  fs1,  0x2C(sp)");
	asm("  fsw  fs2,  0x28(sp)");
	asm("  fsw  fs3,  0x24(sp)");
	asm("  fsw  fs4,  0x20(sp)");
	asm("  fsw  fs5,  0x1C(sp)");
	asm("  fsw  fs6,  0x18(sp)");
	asm("  fsw  fs7,  0x14(sp)");
	asm("  fsw  fs8,  0x10(sp)");
	asm("  fsw  fs9,  0x0C(sp)");
	asm("  fsw  fs10, 0x08(sp)");
	asm("  fsw  fs11, 0x04(sp)");

	asm("  andi a2, a2, ~0xF");       // Align stack
	asm("  mv sp, a2");               // Set stack pointer
	asm("  mv ra, x0");               // Clear return address
	asm("  tail _tina_start");        // Jump to coroutine start

	asm("_tina_swap:");
	asm("  addi sp, sp, -0x68");      // Allocate stack space
	asm("  sw sp, (a0)");             // Save stack pointer

	// Save general-purpose registers
	asm("  sw   ra,   0x64(sp)");
	asm("  sw   s0,   0x60(sp)");
	asm("  sw   s1,   0x5C(sp)");
	asm("  sw   s2,   0x58(sp)");
	asm("  sw   s3,   0x54(sp)");
	asm("  sw   s4,   0x50(sp)");
	asm("  sw   s5,   0x4C(sp)");
	asm("  sw   s6,   0x48(sp)");
	asm("  sw   s7,   0x44(sp)");
	asm("  sw   s8,   0x40(sp)");
	asm("  sw   s9,   0x3C(sp)");
	asm("  sw   s10,  0x38(sp)");
	asm("  sw   s11,  0x34(sp)");

	// Save single-precision floating-point registers
	asm("  fsw  fs0,  0x30(sp)");
	asm("  fsw  fs1,  0x2C(sp)");
	asm("  fsw  fs2,  0x28(sp)");
	asm("  fsw  fs3,  0x24(sp)");
	asm("  fsw  fs4,  0x20(sp)");
	asm("  fsw  fs5,  0x1C(sp)");
	asm("  fsw  fs6,  0x18(sp)");
	asm("  fsw  fs7,  0x14(sp)");
	asm("  fsw  fs8,  0x10(sp)");
	asm("  fsw  fs9,  0x0C(sp)");
	asm("  fsw  fs10, 0x08(sp)");
	asm("  fsw  fs11, 0x04(sp)");

	asm("  lw sp, (a1)");             // Restore stack pointer

	// Restore general-purpose registers
	asm("  lw   ra,   0x64(sp)");
	asm("  lw   s0,   0x60(sp)");
	asm("  lw   s1,   0x5C(sp)");
	asm("  lw   s2,   0x58(sp)");
	asm("  lw   s3,   0x54(sp)");
	asm("  lw   s4,   0x50(sp)");
	asm("  lw   s5,   0x4C(sp)");
	asm("  lw   s6,   0x48(sp)");
	asm("  lw   s7,   0x44(sp)");
	asm("  lw   s8,   0x40(sp)");
	asm("  lw   s9,   0x3C(sp)");
	asm("  lw   s10,  0x38(sp)");
	asm("  lw   s11,  0x34(sp)");

	// Restore single-precision floating-point registers
	asm("  flw  fs0,  0x30(sp)");
	asm("  flw  fs1,  0x2C(sp)");
	asm("  flw  fs2,  0x28(sp)");
	asm("  flw  fs3,  0x24(sp)");
	asm("  flw  fs4,  0x20(sp)");
	asm("  flw  fs5,  0x1C(sp)");
	asm("  flw  fs6,  0x18(sp)");
	asm("  flw  fs7,  0x14(sp)");
	asm("  flw  fs8,  0x10(sp)");
	asm("  flw  fs9,  0x0C(sp)");
	asm("  flw  fs10, 0x08(sp)");
	asm("  flw  fs11, 0x04(sp)");

	asm("  addi sp, sp, 0x68");       // Deallocate stack space
	asm("  mv a0, a2");               // Set return value
	asm("  ret");                     // Return to caller

#elif TINA_ABI_riscv32i
	asm("_tina_init_stack:");
	asm("  addi sp, sp, -0x38");         // Allocate stack space
	asm("  sw sp, (a1)");                // Save stack pointer
	asm("  sw ra,   0x34(sp)");          // Save return address
	asm("  sw s0,   0x30(sp)");          // Save s0
	asm("  sw s1,   0x2C(sp)");          // Save s1
	asm("  sw s2,   0x28(sp)");          // Save s2
	asm("  sw s3,   0x24(sp)");          // Save s3
	asm("  sw s4,   0x20(sp)");          // Save s4
	asm("  sw s5,   0x1C(sp)");          // Save s5
	asm("  sw s6,   0x18(sp)");          // Save s6
	asm("  sw s7,   0x14(sp)");          // Save s7
	asm("  sw s8,   0x10(sp)");          // Save s8
	asm("  sw s9,   0x0C(sp)");          // Save s9
	asm("  sw s10,  0x08(sp)");          // Save s10
	asm("  sw s11,  0x04(sp)");          // Save s11
	asm("  andi a2, a2, ~0xF");          // Align stack
	asm("  mv sp, a2");
	asm("  mv ra, x0");
	asm("  tail _tina_start");

	asm("_tina_swap:");
	asm("  addi sp, sp, -0x38");         // Allocate stack space
	asm("  sw sp, (a0)");                // Save stack pointer
	asm("  sw ra,   0x34(sp)");          // Save return address
	asm("  sw s0,   0x30(sp)");          // Save s0
	asm("  sw s1,   0x2C(sp)");          // Save s1
	asm("  sw s2,   0x28(sp)");          // Save s2
	asm("  sw s3,   0x24(sp)");          // Save s3
	asm("  sw s4,   0x20(sp)");          // Save s4
	asm("  sw s5,   0x1C(sp)");          // Save s5
	asm("  sw s6,   0x18(sp)");          // Save s6
	asm("  sw s7,   0x14(sp)");          // Save s7
	asm("  sw s8,   0x10(sp)");          // Save s8
	asm("  sw s9,   0x0C(sp)");          // Save s9
	asm("  sw s10,  0x08(sp)");          // Save s10
	asm("  sw s11,  0x04(sp)");          // Save s11
	asm("  lw sp, (a1)");                // Restore stack pointer
	asm("  lw ra,   0x34(sp)");          // Restore return address
	asm("  lw s0,   0x30(sp)");          // Restore s0
	asm("  lw s1,   0x2C(sp)");          // Restore s1
	asm("  lw s2,   0x28(sp)");          // Restore s2
	asm("  lw s3,   0x24(sp)");          // Restore s3
	asm("  lw s4,   0x20(sp)");          // Restore s4
	asm("  lw s5,   0x1C(sp)");          // Restore s5
	asm("  lw s6,   0x18(sp)");          // Restore s6
	asm("  lw s7,   0x14(sp)");          // Restore s7
	asm("  lw s8,   0x10(sp)");          // Restore s8
	asm("  lw s9,   0x0C(sp)");          // Restore s9
	asm("  lw s10,  0x08(sp)");          // Restore s10
	asm("  lw s11,  0x04(sp)");          // Restore s11
	asm("  addi sp, sp, 0x38");          // Deallocate stack space
	asm("  mv a0, a2");                  // Set return value to a2
	asm("  ret");                        // Return
#elif TINA_ABI_wasm
	// wasm 后端：JSPI mailbox 实现.
	//
	// 历史:旧版用 emscripten_fiber + Asyncify.问题:emcc fiber rewind_id 是
	//      thread-local,跨 worker 协程恢复会 abort,且 Asyncify 全程序改写
	//      代价高.详见 spike/jspi/results/.
	//
	// 现版:JSPI(WebAssembly.Suspending)直接由 V8 切栈 — 无 rewind_id 限制,
	//      不需要 Asyncify 改写.每个 coro 在 JS 侧有一个 mailbox(in/out
	//      promise+resolver 对),tina_swap 通过 mailbox resolve+await 实现切换.
	//
	// 用法约束(消费者 Makefile 必须满足):
	//   1. 编译加 -sJSPI=1,不要 -sASYNCIFY.
	//   2. 调用 tina_resume / tina_yield 的 wasm 函数链路必须从一个 JSPI
	//      promising 导出进入(emcc 通过 -sJSPI_EXPORTS 标记).否则 mb_await_*
	//      会 trap "can't suspend in non-promising export".
	//   3. JS 端必须实现 Module.__tina = { launch: (coro_ptr) => ... },
	//      在收到 tina_jspi_request_launch 回调时,ccall 一个固定的 promising
	//      导出 _tina_wasm_coro_entry(coro_ptr) 把协程栈起出来.
	//      (典型实现:`Module.ccall('_tina_wasm_coro_entry', null, ['number'],
	//      [coro], { async: true })`.)
	//
	// 当前模型只覆盖 jtask 实际用法 — asymmetric tina_resume/tina_yield 链路.
	// 不支持 tina_swap 的对称切换(jtask 不用,case3 表明 wasm shadow stack
	// 在两个 promising 栈并发时会冲突).如果将来需要,需要每个 coro 切到独立
	// shadow stack 区段,见 spike/jspi/results/case3.md.

	#include <emscripten.h>
	#include <emscripten/stack.h>
	#include <string.h>
	#include <stdlib.h>
	#include <stdint.h>
	#include <stdio.h>

	// === stackful_mini cross-stack tl_current_coro synchronisation ===
	//
	// stackful_mini.c 的 tl_current_coro 是 OS thread-local — 在 native
	// fiber 后端下"OS 线程当前跑哪条 coro"语义成立(同线程同 SP).
	// 在 JSPI 下,**多条 promising 栈共享同一个 worker thread**,V8 切换
	// promising 栈时不切 thread-local,所以 tl_current_coro 会被上一次
	// set 的值"卡住",导致 stackful_yield_with_value 内 tina_yield(tl_current_coro)
	// 拿到错协程,assert _caller != NULL 失败.
	//
	// 解法:每条 promising 栈在 _tina_swap suspend 之前把"自己应该看到的
	// tl_current_coro"存到 wasm local(V8 跨 suspend 保留 wasm local),
	// resume 后还原 — 让该值跟着 promising 栈走,而不是跟着 OS 线程走.
	extern _Thread_local tina* tl_current_coro;

	// === Shadow-stack isolation (per spike/jspi/results/case3.md) ===
	//
	// JSPI 切换 promising 调用栈时,V8 会保存/还原 wasm operand stack 和命名
	// locals,但 **不还原** wasm 的 __stack_pointer global —— 也就是 emcc 用
	// 来管 alloca/取址局部变量的 "shadow stack".所以两个 promising 栈并发
	// 挂起时,它们 alloca 出来的内存在同一片 linear memory 区域里,sp 还原
	// 时机不对就会互相踩.
	//
	// 修法(case3.md 方案 1):每个协程把自己的 shadow stack 区域放在 Tina 的
	// coro buffer 内(每根协程独立 malloc,互不重叠);
	//   - 协程入口立刻 stack_restore 到自己的私有区顶,后续所有 alloca 都
	//     发生在该区域;
	//   - 任何跨 await(mb_await_*)的位置,await 之前 stack_get_current
	//     (在 wasm local 里被 V8 保存),await 之后 stack_restore 还原 —
	//     避免 await 期间别的协程把 sp 改到别处后,我们继续 alloca 时把
	//     sp 当 base.
	extern uintptr_t emscripten_stack_get_current(void);
	extern void _emscripten_stack_restore(uintptr_t);

	// 协程私有 shadow stack 顶端 = buffer 末尾 16 字节对齐处.Tina 的 canary
	// 字段在 buffer[size - sizeof(canary)],wasm 后端 _tina_swap 不查 canary,
	// 整块 buffer 都可作 shadow stack 用.但避开最末尾 16 字节作为安全垫.
	static inline uintptr_t _tina_wasm_shadow_top_for(tina* coro) {
		uintptr_t top = (uintptr_t)coro->buffer + (uintptr_t)coro->size;
		top -= 16;            // safety pad
		top &= ~(uintptr_t)15;
		return top;
	}

	// === JS-side mailbox primitives ===
	//
	// Mailbox key = (uintptr_t)coro pointer cast to int — coro 指针在 wasm32
	// 下 32 位安全,直接用作 Map key.value 通道用 BigInt 携带 void*.
	//
	// IMPORTANT: each emscripten pthread worker has its OWN JS context, so
	// Module.__tina.mb is per-worker. JS Promises cannot cross workers, so
	// the "tina_init on main thread, run on worker" pattern from native
	// jtask doesn't fit JSPI directly — we work around it by:
	//   1. lazily creating the mailbox in *whichever* context first touches
	//      it (resolve_in or await_in, whichever runs first), and
	//   2. designing the protocol so that init's dummy resolve+await pair
	//      can both happen in the worker after tina_init returns and
	//      service_resume drives the first real swap.
	//
	// The C-side _tina_wasm_mb_init is therefore best-effort: it primes the
	// map in whatever thread tina_init ran in. The accessors lazy-create.

	// === FIFO mailbox ===
	//
	// 每个协程一对 in / out 队列.每条消息独立一对 {value, ready_promise,
	// ready_resolve}.resolve_X 入队一条 ready 的消息;await_X 出队下一条
	// (若队列为空就 await 一个未来 producer 的入队信号).这样:
	//
	// 1. resolve / await 顺序无要求 (resolve-before-await 也能拿值).
	// 2. 多条消息按 FIFO 严格定序,不会互相覆盖 value 字段.
	// 3. 一对一 promise — 不会出现"对已 resolved 的 promise 再 resolve 时
	//    value 字段被新值盖掉"的 race.
	//
	// 此外加一个 ready 信号(coro promising 栈第一行 resolve),让 dummy 端
	// 首次 _tina_swap 等到 coro 真的挂在 mb_await_in 之后再 resolve_in,
	// 避免"resolve 早于 await"在乱序队列下的歧义.
	EM_JS(void, _tina_wasm_mb_ensure, (int coro_key), {
		if (!Module.__tina) Module.__tina = { mb: null, launch: null };
		if (!Module.__tina.mb) Module.__tina.mb = new Map();
		var mb = Module.__tina.mb;
		if (!mb.has(coro_key)) {
			function makeQ() {
				return {
					queue: [],          // ready values
					waiters: [],        // resolve() functions waiting for next value
				};
			}
			let readyResolve;
			const ready = new Promise(function(r) { readyResolve = r; });
			mb.set(coro_key, {
				in: makeQ(),
				out: makeQ(),
				ready: ready,
				readyResolve: readyResolve,
			});
		}
	});

	EM_JS(void, _tina_wasm_mb_init, (int coro_key), {
		_tina_wasm_mb_ensure(coro_key);
	});

	EM_JS(void, _tina_wasm_mb_drop, (int coro_key), {
		if (Module.__tina && Module.__tina.mb) Module.__tina.mb.delete(coro_key);
	});

	// 协程 promising 栈第一行调用,通知 dummy 端"我已经在 mb_await_in 上挂着了".
	EM_JS(void, _tina_wasm_mb_signal_ready, (int coro_key), {
		_tina_wasm_mb_ensure(coro_key);
		const e = Module.__tina.mb.get(coro_key);
		e.readyResolve();
	});


	// dummy 端首次启动协程时调用,等到 coro_ready 才返回.
	EM_ASYNC_JS(void, _tina_wasm_mb_wait_ready, (int coro_key), {
		_tina_wasm_mb_ensure(coro_key);
		const e = Module.__tina.mb.get(coro_key);
		await e.ready;
	});

	// FIFO push: producer 端入队.若有 waiter 直接 fulfill;否则推入 queue.
	EM_JS(void, _tina_wasm_mb_resolve_in, (int coro_key, int64_t value), {
		_tina_wasm_mb_ensure(coro_key);
		const q = Module.__tina.mb.get(coro_key).in;
		if (q.waiters.length > 0) {
			const w = q.waiters.shift();
			w(value);
		} else {
			q.queue.push(value);
		}
	});

	EM_JS(void, _tina_wasm_mb_resolve_out, (int coro_key, int64_t value), {
		_tina_wasm_mb_ensure(coro_key);
		const q = Module.__tina.mb.get(coro_key).out;
		if (q.waiters.length > 0) {
			const w = q.waiters.shift();
			w(value);
		} else {
			q.queue.push(value);
		}
	});

	// FIFO pop: consumer 端出队.若 queue 非空立刻拿;否则注册 waiter
	// 等下次 resolve.
	//
	// Shadow-stack:进 JS 之前先把当前 wasm __stack_pointer 存在 JS 闭包里,
	// suspend 期间另一个 promising 栈会修改 sp,醒来后我们用闭包里的值还原.
	// 这比在 C 局部变量里存 saved_sp 可靠 — 不依赖 emcc 是否把局部放 wasm
	// local(若放 shadow stack,值本身就在共享区域,会被踩).
	EM_ASYNC_JS(int64_t, _tina_wasm_mb_await_in, (int coro_key), {
		_tina_wasm_mb_ensure(coro_key);
		const q = Module.__tina.mb.get(coro_key).in;
		const saved_sp = _emscripten_stack_get_current();
		let v;
		if (q.queue.length > 0) {
			v = q.queue.shift();
		} else {
			v = await new Promise(function(resolve) { q.waiters.push(resolve); });
		}
		__emscripten_stack_restore(saved_sp);
		return v;
	});

	EM_ASYNC_JS(int64_t, _tina_wasm_mb_await_out, (int coro_key), {
		_tina_wasm_mb_ensure(coro_key);
		const q = Module.__tina.mb.get(coro_key).out;
		const saved_sp = _emscripten_stack_get_current();
		let v;
		if (q.queue.length > 0) {
			v = q.queue.shift();
		} else {
			v = await new Promise(function(resolve) { q.waiters.push(resolve); });
		}
		__emscripten_stack_restore(saved_sp);
		return v;
	});

	// 让 JS 把这个 coro 在一个新的 promising 调用栈上跑起来,**等到协程
	// 真的挂在 mb_await_in 之后才返回** — 这样首次 _tina_swap (dummy→coro)
	// 走 resolve_in 之前协程已 ready,语义对齐 native(stackful_new 返回时
	// 协程已挂在第一个 yield).
	//
	// pthread worker 的 JS context 不复制 main thread 的 Module.preRun /
	// onRuntimeInitialized 钩子,所以 Module.__tina.launch 不一定预装.
	// 我们就地装:第一次调到这里时如果没有,就自己建一个 — ccall 已经在
	// runtime 初始化阶段被 assignWasmExports 挂到 Module 上了.
	EM_ASYNC_JS(void, _tina_wasm_request_launch, (int coro_key), {
		if (!Module.__tina) Module.__tina = { mb: null, launch: null };
		if (!Module.__tina.launch) {
			if (typeof Module.ccall !== 'function') {
				throw new Error("[tina] Module.ccall not available");
			}
			Module.__tina.launch = function(ptr) {
				return Module.ccall("tina_wasm_coro_entry",
				                    null,
				                    ["number"],
				                    [ptr],
				                    { async: true });
			};
		}
		// 启动 coro 的 promising stack(fire-and-forget — 它会在 mb_await_in
		// 上一直挂着,直到 dummy 端给它 resolve_in).
		const p = Module.__tina.launch(coro_key);
		if (p && typeof p.then === 'function') {
			p.catch(function(e) { err("[tina/launch] coro=0x" + coro_key.toString(16) + " threw: " + e); });
		}
		// 等 coro 跑到 mb_signal_ready 那一行,确保我们后续 resolve_in 时
		// 协程已经在 mb_await_in 等着.
		await Module.__tina.mb.get(coro_key).ready;
	});

	// === Sentinel (放在 _stack_pointer 字段) ===
	//
	// native:_stack_pointer = 真实 SP.JSPI 后端不需要,但上层 tina_swap 会
	// 检查 *sp_from / *sp_to,我们用 coro 指针本身做哨兵.主线程(dummy)
	// 用 _TINA_DUMMY_SP 做哨兵 — _tina_swap 用它区分"哪边是 coro,哪边是
	// dummy",从而决定走 in 还是 out 通道.
	#define _TINA_DUMMY_SP ((void*)(uintptr_t)0xD0DDD0DD)

	// === Forward decl ===
	void _tina_start(tina* coro);

	// 协程入口 — 从 JS ccall 进入 promising 调用栈.立即挂起在 in mailbox,
	// 等首次 tina_resume 唤醒.唤醒后跑 _tina_start(coro),里面会调
	// tina_yield(coro, coro) 把"启动信号"+coro 自身回传给 caller(对齐
	// native 行为:_tina_start 第一行就是 tina_yield(coro, coro)).
	//
	// 函数名故意不以 _ 开头:wasm target 下,以 _ 开头的 C 函数,wasm 符号
	// 也保留前导 _;不以 _ 开头的 C 函数,wasm 符号无前导 _.而 emcc 的
	// EXPORTED_FUNCTIONS 期待 _foo 格式但实际 wasm-ld --export=foo,所以
	// 我们的函数必须取无前导 _ 的名字才能让两边对齐.
	EMSCRIPTEN_KEEPALIVE
	void tina_wasm_coro_entry(tina* coro) {
		int key = (int)(uintptr_t)coro;

		// Shadow-stack 隔离:进入 promising 栈第一件事就把 wasm __stack_pointer
		// 切到本协程的私有区顶.之后这条 promising 栈上所有 alloca / 取址局部
		// 变量都落在 coro->buffer 内,与其它协程的 shadow stack 物理隔离.
		// 见 spike/jspi/results/case3.md "方案 1".
		uintptr_t shadow_top = _tina_wasm_shadow_top_for(coro);
		_emscripten_stack_restore(shadow_top);

		// 进入这条 promising 栈时把 tl_current_coro 设成自己 — 让 user body
		// 内的 stackful_yield 看到正确的 current.之后每次 _tina_swap 醒来
		// 也会再确认一次.
		tl_current_coro = coro;

		// 通知 dummy 端"协程已挂在第一个 await_in 上" — request_launch
		// 那边 await ready promise 之后才返回.
		_tina_wasm_mb_signal_ready(key);

		// !!! 不调 _tina_start !!!
		//
		// native 路径下 _tina_start 第一行 tina_yield(coro, coro) 把"启动 ack"
		// 同步发回 tina_init 调用方 — 那一刻 fork->_caller 是 tina_init 设的
		// &dummy,yield 把它清成 NULL 是对的(因为 tina_init 同时在等这次 yield
		// 返回 dummy,然后 tina_init 自己 return,_caller 状态 = NULL 与"还没
		// 真正被 resume 过"一致).
		//
		// wasm 路径不能复用这个语义 — ccall 启动 fork promising 栈是异步,与
		// stackful_new (调 tina_init) 不在同一个执行链.如果保留 _tina_start 的
		// 第一行 yield,fork 启动后会立刻把 _caller 清 NULL,而 _caller 此刻
		// 是 stackful_resume_with_value 第一次调 tina_resume 时设的 &this_fiber_1
		// — 一旦清 NULL,fork user body 内第一次 yield_control 时 assert
		// _caller != NULL 会失败.
		//
		// 解决:wasm 下跳过 _tina_start 的"启动 ack" yield,直接 mb_await_in
		// 等首次 stackful_resume_with_value 传过来的 value,再跑 body.效果
		// 与 native "tina_init 同步跑过启动 ack,然后第一次 stackful_resume_with_value
		// 让 body 真正开始跑" 等价 — 调用方完全感知不到.
		// (await wrapper 内部已 save+restore sp.)
		int64_t initial_raw = _tina_wasm_mb_await_in(key);
		tl_current_coro = coro;  // 醒来后再确认一次 (跨 await 还原)

		void* value = (void*)(intptr_t)initial_raw;
		value = coro->body(coro, value);

		coro->completed = true;
		// 对齐 native _tina_start 末尾:tina_yield(coro, value) 把 final value
		// 发回 caller.tina_yield 内部会:
		//   1. assert coro->_caller != NULL  ← 此处必须非 NULL
		//   2. 设 coro->_caller = NULL
		//   3. tina_swap(coro, caller, value) → 走 wasm _tina_swap yield path
		//      → mb_resolve_out + mb_await_in
		// caller (stackful_resume_with_value) await_out 收到 final value 后看
		// coro->completed=true 走 cleanup 路径.
		tina_yield(coro, value);
		// tina_yield 不会 return — caller cleanup 后协程被 free,promising
		// 栈被 V8 GC.
	}

	tina* _tina_init_stack(tina* coro, void** sp_loc, void* sp_top) {
		(void)sp_top;

		// 上层 tina_init 会先把 dummy._stack_pointer 当 sp_loc 传进来,
		// native 路径会在 asm 里写 dummy 的 SP — JSPI 后端不需要,直接
		// 写哨兵以满足 _tina_swap 的非空检查.
		*sp_loc = _TINA_DUMMY_SP;

		// 给 coro 挂个非 NULL 哨兵,以及给上层 _tina_start 留一个 caller.
		// 注意:native 路径在这里立即跳转跑 _tina_start 的第一行
		// tina_yield(coro, coro),所以返回时 coro->_caller 已被清成 NULL.
		// JSPI 后端推迟启动到 tina_resume,但 tina_resume 入口要求
		// !coro->_caller — 所以在这里手动清成 NULL,等 tina_resume 自己设.
		coro->_stack_pointer = (void*)coro;
		coro->_caller        = NULL;

		// !! 这里故意不 mb_init / request_launch !!
		//
		// jtask 的 wasm 用法:tina_init 在 main thread 跑(service_loadstring),
		// 但首次 tina_resume 在 worker thread 跑(service.c 的 wasm 分支跳过
		// main thread 上的首次 resume).如果在这里调 mb_init,mailbox 会建在
		// main thread 的 JS 上下文(promise 不能跨 worker);如果调 request_launch,
		// promising export 也起在 main thread.两者都会让 worker 那边看不到.
		//
		// 解决:把 mailbox 创建 + launch 都推迟到 _tina_swap 的"首次 dummy→coro"
		// 路径(那时 caller 已经在目标 worker 上).见 _tina_swap 内的 lazy launch.

		return coro;
	}

	// === Launched flag — per-coro, cross-thread shared ===
	//
	// JSPI 不需要,但上层 _stack_pointer 用 first-yield 信号(coro 自身指针)
	// 区分 "已启动" / "未启动".lazy launch 需要"该协程是否已经被 promising
	// stack 跑起来"的状态.
	//
	// 之前这里用 _Thread_local set,但 jtask scheduler 把同一 service 在多个
	// worker thread 间动态调度 — 同一协程在 worker A 已 launched,worker B
	// 第一次接到时 thread-local 表里没标记,会再次 request_launch,创建第二个
	// promising stack.两个 stack 共享同一 coro->buffer 作 shadow stack →
	// 入口 _emscripten_stack_restore(shadow_top) 把 sp 重置到 buffer 顶 →
	// 与原挂着的 stack 在同一区域 alloca,互踩 JS frame 的 var_buf.
	//
	// 修法:把"已 launched"状态存在 coro->buffer 内的一个固定槽 — buffer 是
	// 协程私有 malloc 区,所有 worker 看同一份(linear memory 共享).
	//
	// **注意**:tina_init 把 tina struct 放在 buffer 起始(line 171
	// `tina* coro = (tina*)aligned;`),所以**不能**写 buffer[0..3]!
	// 那会覆盖 coro->body 函数指针.正确位置:buffer 末尾 safety pad.
	// shadow_top_for 已经从 buffer 末尾留出 16 字节 pad;native canary 占
	// 末尾 4 字节(buffer[size-4..size-1]).我们用 buffer[size-8..size-5]
	// 这 4 字节 — 既不被 shadow stack 用(在 shadow_top 之上),也不与
	// canary 冲突.
	#define _TINA_WASM_LAUNCHED_MAGIC 0x4C4E4348u  /* 'LNCH' */

	static inline volatile uint32_t* _tina_wasm_launched_slot(tina* coro) {
		uint8_t* end = (uint8_t*)coro->buffer + coro->size;
		// canary 在 end-4..end; 我们用 end-8..end-4
		return (volatile uint32_t*)(end - 8);
	}

	static int _tina_wasm_is_launched(tina* coro) {
		if (!coro || !coro->buffer) return 0;
		return *_tina_wasm_launched_slot(coro) == _TINA_WASM_LAUNCHED_MAGIC;
	}
	static void _tina_wasm_mark_launched(tina* coro) {
		if (!coro || !coro->buffer) return;
		*_tina_wasm_launched_slot(coro) = _TINA_WASM_LAUNCHED_MAGIC;
	}
	// 协程销毁时调用 — 清掉 launched flag.必要,因为 stackful_mini free(buffer)
	// 后 malloc 经常返回同一地址,新协程会复用同一段内存;如果 magic 残留,
	// 新协程的 _tina_swap 会跳过 launch+mb_init,死锁.
	static void _tina_wasm_unmark_launched(tina* coro) {
		if (!coro || !coro->buffer) return;
		*_tina_wasm_launched_slot(coro) = 0u;
	}

	void* _tina_swap(void** sp_from, void** sp_to, void* value) {
		// JSPI 后端 _stack_pointer 字段只是哨兵,不是真实 SP.
		// 主线程(dummy)端的 sp_loc 第一次进 swap 时为 NULL — native 路径
		// 靠 asm 当场写值,这里改成补上 _TINA_DUMMY_SP.
		if (*sp_from == NULL) *sp_from = _TINA_DUMMY_SP;
		if (*sp_to   == NULL) *sp_to   = _TINA_DUMMY_SP;

		void* from = *sp_from;
		void* to   = *sp_to;

		// 决定走哪条 mailbox 通道:
		//   from = dummy, to = coro  →  resume:  resolve coro.in,  await coro.out
		//   from = coro,  to = dummy →  yield:   resolve coro.out, await coro.in
		//   coro→coro 不支持(jtask 不用,case3 表明会撞 shadow stack)
		int from_is_dummy = (from == _TINA_DUMMY_SP);
		int to_is_dummy   = (to   == _TINA_DUMMY_SP);
		_TINA_ASSERT(from_is_dummy != to_is_dummy,
			"Tina wasm/JSPI: only dispatcher↔coro swaps supported (asymmetric)");

		int64_t recv_raw;
		int coro_key;
		// Shadow-stack 隔离:由 _tina_wasm_mb_await_in/out 这俩 EM_ASYNC_JS
		// 内部包了 saved_sp + restore 逻辑(在 JS 闭包里,不放 wasm 上),所以
		// 这一层已经不需要再保存/还原 sp.
		// stackful_mini::tl_current_coro 同步:见文件顶端 extern 注释.
		// 这里存 wasm local,let V8 carry across suspend.
		tina* saved_current_coro;
		if (from_is_dummy) {
			// resume(coro).
			// Lazy launch:首次进入时该协程还没 promising 栈,在当前 thread 启动它.
			// launched flag 存在 coro->buffer 末尾(safety pad 内),跨 worker 共享.
			coro_key = (int)(uintptr_t)to;
			if (!_tina_wasm_is_launched((tina*)to)) {
				_tina_wasm_mb_init(coro_key);
				_tina_wasm_request_launch(coro_key);
				_tina_wasm_mark_launched((tina*)to);
			}
			// 即将 suspend.记下当前 tl_current_coro(由 stackful_mini::
			// stackful_resume[_with_value] 入口设为 target coro);醒来后还原
			// 成 saved — 让此条 promising 栈视角下 tl_current_coro 跟着
			// promising 栈走,而不是跟着 OS 线程.
			saved_current_coro = tl_current_coro;
			_tina_wasm_mb_resolve_in(coro_key, (int64_t)(intptr_t)value);
			recv_raw = _tina_wasm_mb_await_out(coro_key);
			tl_current_coro = saved_current_coro;
		} else {
			// yield(self → dummy).
			// 即将 suspend — 醒来后 tl_current_coro 应该回到 self,因为
			// dispatcher 醒来时会把它改成 dispatcher 的 saved.
			coro_key = (int)(uintptr_t)from;
			saved_current_coro = (tina*)from;
			_tina_wasm_mb_resolve_out(coro_key, (int64_t)(intptr_t)value);
			recv_raw = _tina_wasm_mb_await_in(coro_key);
			tl_current_coro = saved_current_coro;
		}

		// 协程死亡(coro->completed)时,上层 _tina_start 会落到 tina_yield
		// 的最后一次发值 — 那次 yield 后 caller(dummy 端)收到 final.
		// caller 收到后该 coro 不应再被 resume.我们在 _tina_swap 里没法
		// 直接判断 completed,而 mb 在 final yield 之后留着也没事(下一次
		// resume 会 trap on assert in tina_resume 上层).但为了避免 mb 泄漏,
		// 由 caller 端在确认 coro->completed 后调用 tina_resume 的清理
		// 路径 — 这是 jtask 上层(quickjs_stackful_mini.c)已经在做的事.

		return (void*)(intptr_t)recv_raw;
	}

	// 公开入口 — 与 native 后端保持同名签名(native 是 noop).
	// drop the JS-side mailbox; called from quickjs_stackful_mini.c when
	// the coro has completed and before its buffer is freed.
	void tina_finalize(tina* coro) {
		if (coro) {
			int key = (int)(uintptr_t)coro;
			_tina_wasm_mb_drop(key);
			_tina_wasm_unmark_launched(coro);
		}
	}
#else
	#error Unhandled target CPU/ABI/Compiler combination!
#endif

#endif // TINA_IMPLEMENTATION

#ifdef __cplusplus
}
#endif

#endif // TINA_H
