// OpenBeken gives the memory of a thread's stack back while the thread still runs on it. Something else can get that memory
// and write to it, and the system finds the end of the stack changed and stops everything. Here it waits until the thread
// is gone. The system also stops everything when there are too many threads: here the new one is refused.

#include "src/new_common.h"
#include "rt_TypeDef.h"
#include "RTX_Config.h"
#include "rt_Task.h"
#include "lsw3_threads.h"

// What a stack that waits begins with. A thread that ends is nowhere near it, and the system only looks at the first word.
typedef struct Waiting
{
	uint32_t untouched;
	struct Waiting* next;
} Waiting;

static Waiting* g_waiting;

static bool IsUsed(const Waiting* stack)
{
	for(int i = 0; i < os_maxtaskrun; i++)
		if(os_active_TCB[i] && (const void*)((P_TCB)os_active_TCB[i])->stack == stack)
			return true;
	return false;
}

void LSW3_Threads_Clean(void)
{
	for(;;)
	{
		Waiting* unused = NULL;
		const uint32_t before = __get_PRIMASK();
		__disable_irq();
		for(Waiting** link = &g_waiting; *link; link = &(*link)->next)
			if(!IsUsed(*link))
			{
				unused = *link;
				*link = unused->next;
				break;
			}
		__set_PRIMASK(before);
		if(!unused)
			return;
		free(unused);
	}
}

OSStatus __real_rtos_create_thread(beken_thread_t thread, uint8_t priority, const char* name, beken_thread_function_t function,
	uint32_t stackSize, beken_thread_arg_t arg);

OSStatus __wrap_rtos_create_thread(beken_thread_t thread, uint8_t priority, const char* name, beken_thread_function_t function,
	uint32_t stackSize, beken_thread_arg_t arg)
{
	LSW3_Threads_Clean();
	int unused = 0;
	for(int i = 0; i < os_maxtaskrun; i++)
		unused += !os_active_TCB[i];
	return unused ? __real_rtos_create_thread(thread, priority, name, function, stackSize, arg) : 1;
}

OSStatus __wrap_rtos_delete_thread(beken_thread_t thread)
{
	LSW3_Threads_Clean();
	const osThreadId id = thread ? (osThreadId)thread : osThreadGetId();
	bool isThread = false;
	for(int i = 0; i < os_maxtaskrun; i++)
		isThread |= os_active_TCB[i] == (void*)id;
	if(!isThread)
		return 1;
	Waiting* stack = (Waiting*)((P_TCB)id)->stack;
	const uint32_t before = __get_PRIMASK();
	__disable_irq();
	stack->next = g_waiting;
	g_waiting = stack;
	__set_PRIMASK(before);
	osThreadTerminate(id);
	return kNoErr;
}
