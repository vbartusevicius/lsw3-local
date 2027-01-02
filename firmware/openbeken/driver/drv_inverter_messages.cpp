extern "C" {
#include "../new_common.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../hal/hal_ota.h"
int lfs_present();
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
}

#include <new>

#include "drv_inverter.h"
#include "drv_inverter_messages.h"
#include "inverter/storage/message_text.h"
#include "inverter/storage/recorder.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

enum class Order : uint8_t { None, Record, GoOn, Stop, Delete };

// The fixed part of the memory is almost full, so both are from the free one: the second only while it records
MessageLog* messages;
MessageLog::Memory* room;
Order order = Order::None;
Recorder::State chipState = Recorder::State::Off;

// Whether it records, over a restart. Just one digit: a damaged file means no
class Wish
{
public:
	bool load()
	{
		byte* text = lfs_present() ? LFS_ReadFile(Name) : nullptr;
		wanted = saved = text && text[0] == '1';
		free(text);
		return wanted;
	}
	void set(bool on)
	{
		wanted = on;
		failures = 0;
	}
	void everySecond()
	{
		if(wanted == saved || failures >= MostFailures || OTA_GetProgress() != -1)
			return;
		if(LFS_WriteFile(Name, reinterpret_cast<const byte*>(wanted ? "1" : "0"), 1, false) == 1)
			saved = wanted;
		else if(++failures == MostFailures)
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: could not save %s", Name);
	}

private:
	static constexpr const char* Name = "/messages.cfg";
	static constexpr uint8_t MostFailures = 3;

	bool wanted = false, saved = false;
	uint8_t failures = 0;
};

Wish wish;

void begin(bool isRestart, const Surroundings& around)
{
	room = static_cast<MessageLog::Memory*>(os_malloc(sizeof(MessageLog::Memory)));
	if(!room)
	{
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: not enough memory to record messages");
		return;
	}
	messages->start(*room, isRestart, USER_SW_VER, around.now);
	Inverter_Monitor().tell(messages);
	wish.set(true);
}

void carryOut(const Surroundings& around)
{
	if(order == Order::Stop)
	{
		messages->stop();
		wish.set(false);
	}
	else if(!messages->isDone() || room)	// it still stores the last ones
		return;
	else if(order == Order::GoOn)
		begin(true, around);
	else if(order != Order::None)
	{
		wish.set(false);
		if(!messages->clear())
			return;
		if(order == Order::Record)
			begin(false, around);
	}
	order = Order::None;
}

const RecordLog* ringNamed(const char* name, MessageLog::Ring& ring)
{
	ring = strcmp(name, "reads") ? MessageLog::Ring::Notable : MessageLog::Ring::Reads;
	return messages && messages->isMounted() ? &messages->ring(ring) : nullptr;
}

FlashChip* flash;

}

void InverterMessages_OnEverySecond(FlashChip& chip, const Recorder& recorder, const Surroundings& around)
{
	if(!messages)
	{
		void* const memory = os_malloc(sizeof(MessageLog));
		if(!memory)
			return;
		messages = new(memory) MessageLog(chip);
		flash = &chip;
		order = wish.load() ? Order::GoOn : Order::None;
	}
	chipState = recorder.state();
	if(chipState != Recorder::State::Working)	// also while everything is erased
		messages->unmount();
	else if(!messages->isMounted() && !chip.busy())
		messages->mount(recorder.bootNumber());
	if(messages->isMounted() && !chip.busy())
		carryOut(around);
	messages->everySecond(Inverter_Monitor(), around);
	if(room && messages->isDone())
	{
		Inverter_Monitor().tell(nullptr);
		os_free(room);
		room = nullptr;
	}
	wish.everySecond();
}

bool InverterMessages_Do(const char* what)
{
	const Order wanted = !strcmp(what, "record") ? Order::Record : !strcmp(what, "stop") ? Order::Stop : !strcmp(what, "delete") ? Order::Delete : Order::None;
	if(wanted == Order::None || !DRV_Mutex_Take(500))
		return false;
	const bool isRecording = messages && messages->state() == MessageLog::State::Recording;
	const bool good = messages && messages->isMounted() && order == Order::None && isRecording == (wanted == Order::Stop);
	if(good)
		order = wanted;
	DRV_Mutex_Free();
	return good;
}

const char* InverterMessages_State(void)
{
	if(!messages || chipState == Recorder::State::Off)
		return "no_chip";
	if(chipState == Recorder::State::Failed || messages->state() == MessageLog::State::Failed)
		return "failed";
	if(!messages->isMounted() || order != Order::None || messages->state() == MessageLog::State::Stopping)
		return "busy";
	return messages->state() == MessageLog::State::Recording ? "recording" : "off";
}

bool InverterMessages_IsEmpty(void)
{
	return !messages || (!messages->ring(MessageLog::Ring::Notable).current() && !messages->ring(MessageLog::Ring::Reads).current());
}

bool InverterMessages_Find(const char* name, const char* from, MessagePosition& position)
{
	MessageLog::Ring ring;
	const RecordLog* const log = ringNamed(name, ring);
	position = {};
	if(!log || flash->busy())
		return false;
	messages->watch(g_timeMs);
	char* rest;
	position.sequence = strtoul(from, &rest, 10);
	position.offset = *rest == '.' ? static_cast<unsigned>(strtoul(rest + 1, &rest, 10)) : 0;
	position.inside = *rest == '.' ? static_cast<unsigned>(strtoul(rest + 1, nullptr, 10)) : 0;
	const Place oldest = log->begin();
	// Before the oldest, or not from this log
	if(position.sequence >= oldest.sequence && position.sequence <= log->current() && position.offset >= oldest.offset && position.offset < FlashChip::SectorSize
		&& position.offset % 4 == 0)
		return true;
	const Place place = !strcmp(from, "tail") ? messages->tail(ring) : oldest;
	position = { place.sequence, place.offset, 0 };
	return true;
}

bool InverterMessages_Write(const char* name, MessagePosition& position, const char*& separator, Text& out)
{
	MessageLog::Ring ring;
	if(!ringNamed(name, ring) || flash->busy())
		return false;
	RecordLog& log = messages->ring(ring);
	uint8_t* const body = static_cast<uint8_t*>(os_malloc(MessageLog::LongestRecord));
	if(!body)
		return false;
	Place place = { static_cast<uint32_t>(position.sequence), static_cast<uint16_t>(position.offset) };
	Record record;
	bool more = false;
	while(log.find(place, record))
	{
		if(place.sequence != position.sequence || place.offset != position.offset)	// the one it was in is gone
			position.inside = 0;
		size_t inside = position.inside;
		more = record.length <= MessageLog::LongestRecord && log.readBody(place, record, body);
		while(more && out.room() > LongestMessage && writeMessage(record, body, inside, separator, out))
			separator = ",";
		position = { place.sequence, place.offset, static_cast<unsigned>(inside) };
		if(more && out.room() <= LongestMessage)
			break;
		place = RecordLog::after(place, record);
		position = { place.sequence, place.offset, 0 };
		more = false;
	}
	if(!more)	// the next record may begin in another sector
		position = { place.sequence, place.offset, 0 };
	os_free(body);
	return more;
}

#endif
