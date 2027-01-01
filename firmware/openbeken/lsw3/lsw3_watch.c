// Notices crashes, a main program that stands still, and restarts, and tells after the restart what it was. A fault would
// otherwise leave the logger standing until the watchdog comes, without any trace.

#include "src/new_common.h"
#include "src/logging/logging.h"
#include "src/hal/hal_generic.h"
#include "src/driver/drv_inverter_restart.h"
#include "src/littlefs/our_lfs.h"
#include "rt_TypeDef.h"
#include "rt_Task.h"
#include "rda_wdt_api.h"
#include "lsw3_restart.h"
#include "lsw3_watch.h"

#define RESTART_FILE	"/restarts.txt"
// NMI, hard, memory, bus and usage fault. All of them: what runs before us switches the last three on, and the SDK's handlers
// for them stand still until the watchdog comes.
#define FIRST_FAULT		-14
#define LAST_FAULT		-10
#define STUCK_AFTER		2000	// thousandths of a second. Looks again every second, until the watchdog comes.

// board.mk puts this behind everything that is cleared at the start
static RestartRecord g_kept __attribute__((section(".kept"), used));
static RestartRecord g_last;
typedef char KeptFits[sizeof(RestartRecord) <= 128 ? 1 : -1];	// the place board.mk leaves for it
static RestartCause g_next = RESTART_ASKED;
static volatile uint32_t g_ticks, g_beat;
static P_TCB volatile g_main;
static char* g_log;
void (*LSW3_NextTick)(void);

extern uint32_t __etext;

static bool IsCode(uint32_t address)
{
	return address >= 0x1800C000 && address < (uint32_t)&__etext;
}

static bool IsMemory(uint32_t address)
{
	return !(address & 3) && ((address >= 0x00100000 && address < 0x00120000) || (address >= 0x00180000 && address < 0x001A8000));
}

// A return address is odd, and there is a call in front of it
static bool IsReturn(uint32_t word)
{
	if(!(word & 1) || !IsCode(word - 5))
		return false;
	const uint16_t* next = (const uint16_t*)(word - 1);
	return (next[-1] & 0xFF87) == 0x4780 || ((next[-2] & 0xF800) == 0xF000 && (next[-1] & 0xD000) == 0xD000);
}

static void FindReturns(const uint32_t* word)
{
	for(int found = 0, i = 0; i < 400 && found < RESTART_TRACE && IsMemory((uint32_t)word); i++, word++)
		if(IsReturn(*word))
			g_kept.trace[found++] = *word;
}

// frame: what the processor put on the stack when it was interrupted
static void Capture(RestartCause cause, const uint32_t* frame, bool hasFloats, const struct OS_TCB* running)
{
	g_kept.cause = cause;
	g_kept.thread = running ? (uint32_t)running->ptask : 0;
	g_kept.at = g_kept.from = 0;
	for(int i = 0; i < RESTART_TRACE; i++)
		g_kept.trace[i] = 0;
	if(!IsMemory((uint32_t)frame) || !IsMemory((uint32_t)(frame + 7)))
		return;
	g_kept.at = frame[6];
	g_kept.from = frame[5];
	FindReturns(frame + (hasFloats ? 26 : 8));
}

static void Leave(void) __attribute__((noreturn));
static void Leave(void)
{
	LSW3_Restart_Seal(&g_kept);
	for(;;)
		rda_sys_softreset();
}

__attribute__((used)) void LSW3_OnFault(const uint32_t* frame, uint32_t mode)
{
	g_kept.code[0] = SCB->CFSR;
	g_kept.code[1] = SCB->HFSR;
	g_kept.code[2] = SCB->CFSR & SCB_CFSR_MEMFAULTSR_Msk ? SCB->MMFAR : SCB->BFAR;
	Capture(RESTART_CRASH, frame, !(mode & 0x10), os_tsk.run);
	Leave();
}

__attribute__((naked)) static void FaultEntry(void)
{
	__asm volatile(
		"tst lr, #4\n"
		"ite eq\n"
		"mrseq r0, msp\n"
		"mrsne r0, psp\n"
		"mov r1, lr\n"
		"b LSW3_OnFault\n");
}

// Every thousandth of a second, in front of the system's own tick
__attribute__((used)) void LSW3_OnTick(void)
{
	const P_TCB watched = g_main;
	const uint32_t* now = (const uint32_t*)__get_PSP();
	const uint32_t late = ++g_ticks - g_beat;
	g_kept.late = late;
	if(IsMemory((uint32_t)now))
	{
		g_kept.lastAt = now[6];
		g_kept.lastFrom = now[5];
		g_kept.lastThread = os_tsk.run ? (uint32_t)os_tsk.run->ptask : 0;
	}
	if(late < STUCK_AFTER || late % 1000 || !watched)
		return;
	const bool runs = os_tsk.run == watched;
	// The system stores r4 to r11, and s16 to s31 if they are used, below what the processor stored
	const uint32_t* frame = (const uint32_t*)(runs ? __get_PSP() : watched->tsk_stack + (watched->stack_frame ? 24 : 8) * 4);
	g_kept.code[0] = watched->state;
	g_kept.code[1] = SCB->ICSR;
	g_kept.code[2] = 0;
	Capture(RESTART_STUCK, frame, !runs && watched->stack_frame, os_tsk.run);
	LSW3_Restart_Seal(&g_kept);
}

__attribute__((naked)) static void TickEntry(void)
{
	__asm volatile(
		"push {r4, lr}\n"
		"bl LSW3_OnTick\n"
		"pop {r4, lr}\n"
		"ldr r0, =LSW3_NextTick\n"
		"ldr r0, [r0]\n"
		"bx r0\n");
}

void LSW3_Watch_Begin(void)
{
	g_last = g_kept;
	memset(&g_kept, 0, sizeof(g_kept));
	LSW3_Restart_Seal(&g_kept);
}

void LSW3_Watch_Start(void)
{
	g_main = (P_TCB)osThreadGetId();
	g_beat = g_ticks;
	for(int fault = FIRST_FAULT; fault <= LAST_FAULT; fault++)
		NVIC_SetVector((IRQn_Type)fault, (uint32_t)FaultEntry);
	LSW3_NextTick = (void (*)(void))NVIC_GetVector(SysTick_IRQn);
	NVIC_SetVector(SysTick_IRQn, (uint32_t)TickEntry);
}

void LSW3_Watch_Beat(uint32_t seconds, uint32_t time, uint32_t freeMemory)
{
	g_beat = g_ticks;
	g_kept.cause = RESTART_NOTHING;
	g_kept.seconds = seconds;
	g_kept.time = time;
	g_kept.freeMemory = freeMemory;
	LSW3_Restart_Seal(&g_kept);
}

void LSW3_Watch_NextRestart(RestartCause cause) { g_next = cause; }
RestartCause LSW3_Watch_LastRestart(void) { return LSW3_Restart_Cause(&g_last); }

void LSW3_Watch_Report(const char* version)
{
	char line[RESTART_LINE];
	g_log = (char*)calloc(1, RESTART_LOG);
	if(!g_log)
		return;
	byte* old = lfs_present() ? LFS_ReadFile(RESTART_FILE) : NULL;
	if(old)
		strncpy(g_log, (const char*)old, RESTART_LOG - 1);
	free(old);
	LSW3_Restart_Line(&g_last, version, line, sizeof(line));
	ADDLOG_INFO(LOG_FEATURE_GENERAL, "Last restart: %s", line);
	LSW3_Restart_Append(g_log, line);
	// A logger whose owner never changed anything does not even have a file system
	if(lfs_present())
		LFS_WriteFile(RESTART_FILE, (const byte*)g_log, strlen(g_log), false);
}

const char* InverterRestart_Name(void) { return LSW3_Restart_Name(LSW3_Restart_Cause(&g_last)); }
const char* InverterRestart_Log(void) { return g_log ? g_log : ""; }

// Inside the system, what the thread had asked for is on its stack. Otherwise this is the thread itself.
static void Halt(uint32_t caller) __attribute__((noreturn));
static void Halt(uint32_t caller)
{
	__disable_irq();
	const uint32_t* stack = (const uint32_t*)__get_PSP();
	Capture(RESTART_HALTED, __get_IPSR() ? stack : NULL, false, os_tsk.run);
	if(!__get_IPSR())
	{
		g_kept.at = caller;
		FindReturns(stack);
	}
	Leave();
}

// The system and libraries report here what they cannot handle. Everything would stop then, until the watchdog comes.
void __wrap_error(const char* format, ...)
{
	va_list values;
	va_start(values, format);
	g_kept.code[0] = (uint32_t)format;
	g_kept.code[1] = va_arg(values, uint32_t);
	g_kept.code[2] = va_arg(values, uint32_t);
	va_end(values);
	Halt((uint32_t)__builtin_return_address(0));
}

void __wrap_mbed_die(void)
{
	g_kept.code[0] = g_kept.code[1] = g_kept.code[2] = 0;
	Halt((uint32_t)__builtin_return_address(0));
}

void __real_HAL_RebootModule(void);

void __wrap_HAL_RebootModule(void)
{
	g_kept.cause = g_next;
	g_kept.at = (uint32_t)__builtin_return_address(0);
	g_kept.from = 0;
	LSW3_Restart_Seal(&g_kept);
	__real_HAL_RebootModule();
}
