#include "poll_plan.h"

namespace inverter {

namespace {

unsigned endOf(const RegisterRange& range) { return range.start + range.count; }

bool contains(const RegisterRange& outer, const RegisterRange& inner)
{
	return outer.function == inner.function && inner.start >= outer.start && endOf(inner) <= endOf(outer);
}

}

void PollPlan::build(const Profile& profile)
{
	count = 0;
	definition = profile.definition();
	for(const Block& block : profile.blocks())
		add({ block.range, block.period, block.shorterCount, false });
	ownBlocks = count;
	if(definition)
		addDefinition();
}

bool PollPlan::add(const PlannedRead& read)
{
	if(count == MaxReads)
		return false;
	reads[count++] = read;
	return true;
}

RegisterRange PollPlan::remainder(RegisterRange run) const
{
	for(size_t i = 0; i < ownBlocks; i++)
	{
		const RegisterRange& block = reads[i].range;
		if(block.function != run.function || run.start < block.start || run.start >= endOf(block))
			continue;
		const unsigned end = endOf(run), start = endOf(block) < end ? endOf(block) : end;
		run.start = static_cast<uint16_t>(start);
		run.count = static_cast<uint8_t>(end - start);
	}
	return run;
}

void PollPlan::addDefinition()
{
	const Definition& source = *definition;
	const Period period = ownBlocks ? Period::Slow : Period::Medium;
	PlannedRead current = {};
	for(const RegisterRange& needed : source.runs)
	{
		const RegisterRange run = remainder(needed);
		if(!run.count)
			continue;
		const unsigned gap = run.start - endOf(current.range);
		if(current.range.count && run.function == current.range.function
			&& (source.gap < 0 || gap <= static_cast<unsigned>(source.gap)) && endOf(run) - current.range.start <= source.longest)
		{
			current.joined = true;
			current.range.count = static_cast<uint8_t>(endOf(run) - current.range.start);
			continue;
		}
		if(current.range.count)
			add(current);
		current = { run, period, 0, false };
	}
	if(current.range.count)
		add(current);
}

size_t PollPlan::split(size_t index)
{
	const PlannedRead joined = reads[index];
	size_t added = 0;
	for(const RegisterRange& needed : definition->runs)
	{
		const RegisterRange run = remainder(needed);
		if(!run.count || !contains(joined.range, run))
			continue;
		const PlannedRead exact = { run, joined.period, 0, false };
		if(!added)
			reads[index] = exact;
		else if(!add(exact))
			break;	// shortcut: a Deye three-phase that refuses every joined read needs 159, raise MaxReads when one does
		added++;
	}
	return added;
}

}
