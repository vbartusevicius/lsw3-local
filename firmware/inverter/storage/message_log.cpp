#include "message_log.h"

#include "recorder.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint8_t HasAddress = 0x80, HasRepeats = 0x40, OriginBits = 0x07;
constexpr size_t Worthwhile = 640;		// bytes; larger records would leave more of each sector empty
constexpr size_t LongestText = 120;

bool isRead(uint8_t function) { return !changesInverter(function); }

}

size_t packHead(const MessageHead& head, uint8_t (&bytes)[LongestHead])
{
	const bool hasAddress = head.from, hasRepeats = head.times;
	size_t used = 0;
	const auto put = [&](const void* data, size_t length)
	{
		memcpy(bytes + used, data, length);
		used += length;
	};
	const uint8_t what = static_cast<uint8_t>(static_cast<uint8_t>(head.by) | (hasAddress ? HasAddress : 0) | (hasRepeats ? HasRepeats : 0));
	put(&head.at, sizeof(head.at));
	put(&head.took, sizeof(head.took));
	put(&head.received, sizeof(head.received));
	put(&head.sent, 1);
	put(&head.kind, 1);
	put(&head.outcome, 1);
	put(&what, 1);
	if(hasAddress)
		put(&head.from, sizeof(head.from));
	if(hasRepeats)
	{
		put(&head.until, sizeof(head.until));
		put(&head.times, sizeof(head.times));
	}
	return used;
}

size_t unpackHead(const uint8_t* bytes, size_t length, MessageHead& head)
{
	size_t used = 0;
	bool good = true;
	const auto take = [&](void* data, size_t count)
	{
		good = good && used + count <= length;
		if(good)
			memcpy(data, bytes + used, count);
		used += count;
	};
	uint8_t what = 0;
	head = {};
	take(&head.at, sizeof(head.at));
	take(&head.took, sizeof(head.took));
	take(&head.received, sizeof(head.received));
	take(&head.sent, 1);
	take(&head.kind, 1);
	take(&head.outcome, 1);
	take(&what, 1);
	head.by = static_cast<Origin>(what & OriginBits);
	if(what & HasAddress)
		take(&head.from, sizeof(head.from));
	if(what & HasRepeats)
	{
		take(&head.until, sizeof(head.until));
		take(&head.times, sizeof(head.times));
	}
	return good && used + head.sent + head.received <= length ? used : 0;
}

uint32_t markOf(const Profile* profile)
{
	return profile ? 0x10000u | modbusCrc(reinterpret_cast<const uint8_t*>(profile->id()), strlen(profile->id())) : 0;
}

const Profile* profileOfMark(uint32_t mark)
{
	for(const Profile* profile : allProfiles())
		if(mark == markOf(profile))
			return profile;
	return nullptr;
}

MessageLog::MessageLog(FlashChip& chip)
	: rings{ { chip, FirstSector, NotableSectors, RecordLog::MessageMark }, { chip, FirstSector + NotableSectors, ReadsSectors, RecordLog::MessageMark } },
	  chip(chip)
{
}

void MessageLog::mount(uint32_t number)
{
	boot = number;
	for(RecordLog& ring : rings)
	{
		ring.mount();
		// The history may have stored nothing since its number was taken, for example at night
		const uint32_t newest = ring.newestBoot();
		boot = newest >= boot ? newest + 1 : boot;
	}
	for(size_t i = 0; i < Rings; i++)
	{
		withoutTime[i] = rings[i].startOf(rings[i].current());
		timesMissing[i] = true;
	}
	mounted = true;
}

void MessageLog::start(Memory& room, bool isRestart, const char* version, Millis now)
{
	memory = &room;
	memset(memory->repeats, 0, sizeof(memory->repeats));
	for(Page& page : pages)
		page = {};
	isOpen = false;
	profile = nullptr;
	current = State::Recording;
	char text[LongestText];
	Text out(text, sizeof(text));
	out.addFormat("%s, firmware %s", isRestart ? "Logger restarted" : "Recording started", version);
	note(MessageHead::Kind::Started, text, now);
}

void MessageLog::stop()
{
	if(current != State::Recording)
		return;
	for(Memory::Repeat& repeat : memory->repeats)
		sumUp(repeat);
	isOpen = false;
	current = State::Stopping;
}

bool MessageLog::clear()
{
	if(!isDone() || !rings[clearing].clear(cleared))
		return false;
	cleared = 0;
	clearing = (clearing + 1) % Rings;
	if(clearing)
		return false;
	mount(boot);
	current = State::Off;
	return true;
}

Place MessageLog::tail(Ring which)
{
	RecordLog& log = ring(which);
	return log.current() > 1 ? log.startOf(log.current() - 1) : log.begin();
}

void MessageLog::asked(Origin who, IpAddress program, const uint8_t* message, size_t length, Millis now)
{
	isOpen = current == State::Recording && length <= 255;
	if(!isOpen)
		return;
	memcpy(memory->question, message, length);
	asking = length;
	askedAt = now;
	by = who;
	from = program;
}

void MessageLog::answered(Outcome outcome, const uint8_t* message, size_t length, Millis now)
{
	if(!isOpen || current != State::Recording)
		return;
	isOpen = false;
	if(isRepeat(outcome, outcome == Outcome::Refused && length > 2 ? message[2] : 0, now))
		return;
	MessageHead head = {};
	head.at = askedAt;
	head.took = static_cast<uint16_t>(now - askedAt);
	head.from = from;
	head.sent = static_cast<uint8_t>(asking);
	head.received = static_cast<uint16_t>(length);
	head.by = by;
	head.outcome = outcome;
	add(head, memory->question, message);
}

// At night, the same few questions stay without an answer for hours
bool MessageLog::isRepeat(Outcome outcome, uint8_t refusal, Millis now)
{
	using Repeat = Memory::Repeat;
	if(outcome == Outcome::Answered || asking != sizeof(Repeat::message) || !isRead(memory->question[1]))
		return false;
	Repeat* place = &memory->repeats[0];
	for(Repeat& repeat : memory->repeats)
	{
		if(repeat.used && !memcmp(repeat.message, memory->question, asking) && repeat.refusal == refusal && repeat.by == by
			&& repeat.outcome == outcome && repeat.from == from)
		{
			if(!repeat.times++)
				repeat.first = askedAt;
			repeat.last = now;
			return true;
		}
		if(place->used && (!repeat.used || now - repeat.last > now - place->last))
			place = &repeat;
	}
	sumUp(*place);
	*place = { {}, refusal, by, outcome, from, true, 0, now, now, now };
	memcpy(place->message, memory->question, asking);
	return false;
}

void MessageLog::sumUp(Memory::Repeat& repeat)
{
	if(!repeat.used || !repeat.times)
		return;
	MessageHead head = {};
	head.at = repeat.first;
	head.until = repeat.last;
	head.times = repeat.times;
	head.from = repeat.from;
	head.sent = sizeof(repeat.message);
	head.by = repeat.by;
	head.outcome = repeat.outcome;
	const uint8_t refused[] = { repeat.message[0], static_cast<uint8_t>(repeat.message[1] | 0x80), repeat.refusal };
	head.received = repeat.outcome == Outcome::Refused ? sizeof(refused) : 0;
	add(head, repeat.message, refused);
	repeat.times = 0;
}

void MessageLog::note(MessageHead::Kind kind, const char* text, Millis now)
{
	MessageHead head = {};
	head.at = now;
	head.kind = kind;
	head.sent = static_cast<uint8_t>(strlen(text));
	add(head, reinterpret_cast<const uint8_t*>(text), nullptr);
}

void MessageLog::add(const MessageHead& head, const uint8_t* sent, const uint8_t* received)
{
	// Reads of other programs, too: one that asks every few seconds would push out everything else
	const bool isCommon = head.kind == MessageHead::Kind::Exchange && head.outcome == Outcome::Answered && isRead(sent[1]);
	const size_t which = static_cast<size_t>(isCommon ? Ring::Reads : Ring::Notable);
	Page& page = pages[which];
	uint8_t bytes[LongestHead];
	const size_t length = packHead(head, bytes);
	const size_t start = page.used ? page.used : sizeof(RecordStart);
	if(start + length + head.sent + head.received > LongestRecord)
	{
		page.missed++;
		return;
	}
	if(!page.used)
		page.oldest = head.at;
	uint8_t* to = memory->page[which] + start;
	memcpy(to, bytes, length);
	memcpy(to + length, sent, head.sent);
	if(head.received)
		memcpy(to + length + head.sent, received, head.received);
	page.used = start + length + head.sent + head.received;
}

void MessageLog::followLink(const Monitor& monitor, Millis now)
{
	const Profile* const present = monitor.link() == Link::Online ? monitor.profile() : nullptr;
	if(present == profile)
		return;
	if(present)
	{
		char text[LongestText];
		Text out(text, sizeof(text));
		out.addFormat("%s, %lu baud%s", present->name(), static_cast<unsigned long>(monitor.speed().value), monitor.isRecognised() ? "" : ", chosen by hand");
		note(MessageHead::Kind::Found, text, now);
	}
	else
		note(MessageHead::Kind::Lost, "", now);
	profile = present;
}

void MessageLog::everySecond(const Monitor& monitor, const Surroundings& around)
{
	if(!mounted)
		return;
	if(current == State::Recording)
	{
		for(Memory::Repeat& repeat : memory->repeats)
			if(repeat.used && around.now - repeat.since >= RepeatPeriod)
			{
				sumUp(repeat);
				repeat.since = around.now;
			}
		const Profile* const present = monitor.link() == Link::Online ? monitor.profile() : nullptr;
		if(present != profile && profile)	// what is waiting belongs to the one before
			for(const Ring which : { Ring::Notable, Ring::Reads })
				store(which, monitor, around);
		if(!profile || (!pages[0].used && !pages[1].used))
			followLink(monitor, around.now);
	}
	if(current == State::Recording || current == State::Stopping)
	{
		for(const Ring which : { Ring::Notable, Ring::Reads })
		{
			const Page& page = pages[static_cast<size_t>(which)];
			const bool isWatched = watched.isRunning() && !watched.passed(around.now, WatchTime);
			ring(which).tick();
			if(page.used && (which == Ring::Notable || current == State::Stopping || isWatched || page.used >= Worthwhile || around.now - page.oldest >= Patience))
				store(which, monitor, around);
		}
		if(rings[0].isBroken() || rings[1].isBroken())
			current = State::Failed;
		else if(current == State::Stopping && !pages[0].used && !pages[1].used)
			current = State::Off;
	}
	if(!around.time || chip.busy())
		return;
	for(size_t i = 0; i < Rings; i++)
		timesMissing[i] = timesMissing[i] && !rings[i].addTimes(withoutTime[i], boot, around.time - around.uptime);
}

void MessageLog::store(Ring which, const Monitor& monitor, const Surroundings& around)
{
	const size_t index = static_cast<size_t>(which);
	Page& page = pages[index];
	if(!page.used)
		return;
	const RecordStart start = { around.now, markOf(profile ? profile : monitor.choice()) };
	memcpy(memory->page[index], &start, sizeof(start));
	const Record record = { boot, around.uptime, around.time, static_cast<uint16_t>(page.used), 0, true };
	Place place;
	if(!rings[index].append(record, memory->page[index], place))
		return;
	const uint32_t missed = page.missed;
	page = {};
	if(!missed)
		return;
	char text[LongestText];
	Text out(text, sizeof(text));
	out.addFormat("%lu %s came too quickly to be kept", static_cast<unsigned long>(missed), which == Ring::Reads ? "reads" : "messages");
	note(MessageHead::Kind::Missed, text, around.now);
}

}
