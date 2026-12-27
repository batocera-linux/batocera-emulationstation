#pragma once
#ifndef ES_CORE_COMPONENTS_LIST_GROUPING_H
#define ES_CORE_COMPONENTS_LIST_GROUPING_H

// Grouping / sorting logic shared by ImageGridComponent and TextListComponent

#include "BindingManager.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <numeric>
#include <string>
#include <unordered_map>
#include <vector>

class GroupBinding : public IBindable
{
public:
	GroupBinding(const std::string& name, const int count)
	{
		_name = name;
		_count = count;
	}

	BindableProperty getProperty(const std::string& name) override
	{
		if (name == "name") return _name;
		if (name == "count") return _count;
		return BindableProperty::Null;
	}

	std::string getBindableTypeName() override { return "group"; }
private:
	std::string _name;
	int _count = 0;
};

// Sort value of an entry (sortBy): numeric if the whole text is a number, otherwise natural comparison
struct ListSortKey
{
	std::string text;
	double number = 0;
	bool isNumber = false;
};

inline ListSortKey makeListSortKey(const std::string& text)
{
	ListSortKey key;
	key.text = text;

	if (!text.empty() && (std::isdigit((unsigned char) text[0]) || text[0] == '-' || text[0] == '+' || text[0] == '.'))
	{
		char* end = nullptr;
		double value = std::strtod(text.c_str(), &end);
		if (end != text.c_str() && *end == '\0')
		{
			key.number = value;
			key.isNumber = true;
		}
	}

	return key;
}

// "Natural" order: "Game 2" < "Game 10", case-insensitive (ASCII)
inline int compareListNatural(const std::string& a, const std::string& b)
{
	size_t i = 0, j = 0;
	while (i < a.size() && j < b.size())
	{
		if (std::isdigit((unsigned char) a[i]) && std::isdigit((unsigned char) b[j]))
		{
			size_t si = i, sj = j;
			while (si < a.size() && a[si] == '0') si++;
			while (sj < b.size() && b[sj] == '0') sj++;

			size_t ei = si, ej = sj;
			while (ei < a.size() && std::isdigit((unsigned char) a[ei])) ei++;
			while (ej < b.size() && std::isdigit((unsigned char) b[ej])) ej++;

			const size_t li = ei - si, lj = ej - sj;
			if (li != lj)
				return li < lj ? -1 : 1;

			int c = a.compare(si, li, b, sj, lj);
			if (c != 0)
				return c < 0 ? -1 : 1;

			i = ei;
			j = ej;
		}
		else
		{
			int ca = std::toupper((unsigned char) a[i]);
			int cb = std::toupper((unsigned char) b[j]);
			if (ca != cb)
				return ca < cb ? -1 : 1;

			i++;
			j++;
		}
	}

	if (i < a.size()) return 1;
	if (j < b.size()) return -1;
	return 0;
}

inline int compareListSortKeys(const ListSortKey& a, const ListSortKey& b)
{
	if (a.isNumber && b.isNumber)
		return a.number < b.number ? -1 : (a.number > b.number ? 1 : 0);

	return compareListNatural(a.text, b.text);
}

// Position of the label in a list of pinned groups (case-insensitive), -1 if it is not in the list
inline int findGroupLabel(const std::vector<std::string>& labels, const std::string& label)
{
	for (int i = 0; i < (int)labels.size(); i++)
	{
		const std::string& pinned = labels[i];
		if (pinned.size() != label.size())
			continue;

		bool same = true;
		for (size_t c = 0; c < label.size() && same; c++)
			same = std::toupper((unsigned char) pinned[c]) == std::toupper((unsigned char) label[c]);

		if (same)
			return i;
	}

	return -1;
}

// Returns the wanted order of the entries: order[k] = current index of the entry that takes position k.
// Contiguous groups (only if groupKeys is not empty), then sortValues (only if not empty), then insertion order.
inline std::vector<int> computeListOrder(const std::vector<std::string>& groupKeys, const std::vector<std::string>& sortValues,
	const std::vector<int>& sourceIndex, bool sortByLabel, bool descending,
	const std::vector<std::string>& groupsAtStart, const std::vector<std::string>& groupsAtEnd)
{
	const int count = (int)sourceIndex.size();

	std::vector<int> ranks(count, 0);

	if (!groupKeys.empty())
	{
		// Entries traversed in original insertion order, so that "first appearance" has a stable meaning
		std::vector<int> source(count);
		std::iota(source.begin(), source.end(), 0);
		std::stable_sort(source.begin(), source.end(), [&sourceIndex](int a, int b) { return sourceIndex[a] < sourceIndex[b]; });

		std::unordered_map<std::string, int> rankByKey;
		std::vector<std::string> distinct;
		for (int idx : source)
			if (rankByKey.emplace(groupKeys[idx], (int)distinct.size()).second)
				distinct.push_back(groupKeys[idx]);

		if (sortByLabel)
		{
			// Case-insensitive alphabetical (ASCII); on ties, binary order to stay deterministic
			std::sort(distinct.begin(), distinct.end(), [](const std::string& a, const std::string& b)
			{
				const size_t n = std::min(a.size(), b.size());
				for (size_t i = 0; i < n; i++)
				{
					int ca = std::toupper((unsigned char) a[i]);
					int cb = std::toupper((unsigned char) b[i]);
					if (ca != cb)
						return ca < cb;
				}

				return a.size() != b.size() ? a.size() < b.size() : a < b;
			});
		}

		// Pinned groups: setGroupsAtStart first, then all the others, then setGroupsAtEnd (each in the order given by the caller).
		// A label present in both lists stays at the start.
		auto endOfStart = std::stable_partition(distinct.begin(), distinct.end(), [&](const std::string& key) { return findGroupLabel(groupsAtStart, key) >= 0; });
		std::stable_sort(distinct.begin(), endOfStart, [&](const std::string& a, const std::string& b) { return findGroupLabel(groupsAtStart, a) < findGroupLabel(groupsAtStart, b); });

		auto firstAtEnd = std::stable_partition(endOfStart, distinct.end(), [&](const std::string& key) { return findGroupLabel(groupsAtEnd, key) < 0; });
		std::stable_sort(firstAtEnd, distinct.end(), [&](const std::string& a, const std::string& b) { return findGroupLabel(groupsAtEnd, a) < findGroupLabel(groupsAtEnd, b); });

		// distinct is now in the final group order
		for (int g = 0; g < (int)distinct.size(); g++)
			rankByKey[distinct[g]] = g;

		for (int i = 0; i < count; i++)
			ranks[i] = rankByKey[groupKeys[i]];
	}

	std::vector<ListSortKey> sortKeys;
	sortKeys.reserve(sortValues.size());
	for (const auto& value : sortValues)
		sortKeys.push_back(makeListSortKey(value));

	std::vector<int> order(count);
	std::iota(order.begin(), order.end(), 0);
	std::stable_sort(order.begin(), order.end(), [&](int a, int b)
	{
		if (ranks[a] != ranks[b])
			return ranks[a] < ranks[b];

		if (!sortKeys.empty())
		{
			const ListSortKey& ka = sortKeys[a];
			const ListSortKey& kb = sortKeys[b];

			if (ka.text.empty() != kb.text.empty())
				return !ka.text.empty(); // missing values last, regardless of direction

			int c = compareListSortKeys(ka, kb);
			if (c != 0)
				return descending ? c > 0 : c < 0;
		}

		return sourceIndex[a] < sourceIndex[b];
	});

	return order;
}

#endif // ES_CORE_COMPONENTS_LIST_GROUPING_H
