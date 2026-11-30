#include "utils/metacombine.h"

#include <cctype>
#include <cstring>
#include <set>
#include <unordered_map>

namespace
{
	constexpr const char* kBeginPrefix = "<!-- [ZeroIV:begin ";
	constexpr const char* kEndMarker = "<!-- [ZeroIV:end] -->";

	std::string lower_copy(std::string s)
	{
		for (char& c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	std::string trim_copy(const std::string& s)
	{
		size_t a = 0;
		while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
			++a;
		size_t b = s.size();
		while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
			--b;
		return s.substr(a, b - a);
	}

	std::string sanitize_marker_value(const std::string& s)
	{
		std::string out;
		out.reserve(s.size());
		for (char c : s)
		{
			if (c == '-' || c == '>' || c == '<' || c == '[' || c == ']' ||
				std::isspace(static_cast<unsigned char>(c)))
				out.push_back('_');
			else
				out.push_back(c);
		}
		return out;
	}

	bool starts_with_at(const std::string& s, size_t pos, const char* prefix)
	{
		const size_t len = std::strlen(prefix);
		return pos + len <= s.size() && s.compare(pos, len, prefix) == 0;
	}

	bool is_tag_boundary(char c)
	{
		return c == '>' || c == '/' || std::isspace(static_cast<unsigned char>(c));
	}

	// Advances past `>` of an opening/self-closing tag starting at `pos` (`<...`).
	// Sets `selfClosing` if it ended with `/>`. Returns npos on malformed XML.
	size_t find_tag_end(const std::string& xml, size_t pos, bool& selfClosing)
	{
		selfClosing = false;
		char quote = 0;
		for (size_t i = pos + 1; i < xml.size(); ++i)
		{
			const char c = xml[i];
			if (quote != 0)
			{
				if (c == quote)
					quote = 0;
				continue;
			}
			if (c == '"' || c == '\'')
			{
				quote = c;
				continue;
			}
			if (c == '>')
			{
				size_t j = i;
				while (j > pos + 1 && std::isspace(static_cast<unsigned char>(xml[j - 1])))
					--j;
				selfClosing = (j > pos + 1 && xml[j - 1] == '/');
				return i + 1;
			}
		}
		return std::string::npos;
	}

	size_t skip_comment(const std::string& xml, size_t pos)
	{
		const size_t end = xml.find("-->", pos + 4);
		return end == std::string::npos ? std::string::npos : end + 3;
	}

	// Finds `<Container>...</Container>` body range [bodyStart, bodyEnd).
	bool find_section(const std::string& xml, const char* containerTag,
		size_t& bodyStart, size_t& bodyEnd)
	{
		const size_t tagLen = std::strlen(containerTag);
		size_t pos = 0;
		while (pos < xml.size())
		{
			const size_t lt = xml.find('<', pos);
			if (lt == std::string::npos)
				return false;
			if (starts_with_at(xml, lt, "<!--"))
			{
				const size_t next = skip_comment(xml, lt);
				if (next == std::string::npos)
					return false;
				pos = next;
				continue;
			}
			if (lt + 1 + tagLen < xml.size() &&
				xml.compare(lt + 1, tagLen, containerTag) == 0 &&
				is_tag_boundary(xml[lt + 1 + tagLen]))
			{
				bool selfClosing = false;
				const size_t afterOpen = find_tag_end(xml, lt, selfClosing);
				if (afterOpen == std::string::npos)
					return false;
				if (selfClosing)
					return false;

				const std::string closeTag = std::string("</") + containerTag + ">";
				size_t scan = afterOpen;
				while (scan < xml.size())
				{
					const size_t nextLt = xml.find('<', scan);
					if (nextLt == std::string::npos)
						return false;
					if (starts_with_at(xml, nextLt, "<!--"))
					{
						const size_t next = skip_comment(xml, nextLt);
						if (next == std::string::npos)
							return false;
						scan = next;
						continue;
					}
					if (starts_with_at(xml, nextLt, closeTag.c_str()))
					{
						bodyStart = afterOpen;
						bodyEnd = nextLt;
						return true;
					}
					scan = nextLt + 1;
				}
				return false;
			}
			pos = lt + 1;
		}
		return false;
	}

	// Scans one `<Item ...>...</Item>` starting at `itemStart` (supporting nested `<Item>`).
	size_t find_item_end(const std::string& xml, size_t itemStart)
	{
		bool selfClosing = false;
		size_t pos = find_tag_end(xml, itemStart, selfClosing);
		if (pos == std::string::npos)
			return std::string::npos;
		if (selfClosing)
			return pos;

		int depth = 1;
		while (pos < xml.size() && depth > 0)
		{
			const size_t lt = xml.find('<', pos);
			if (lt == std::string::npos)
				return std::string::npos;
			if (starts_with_at(xml, lt, "<!--"))
			{
				const size_t next = skip_comment(xml, lt);
				if (next == std::string::npos)
					return std::string::npos;
				pos = next;
				continue;
			}
			if (lt + 5 < xml.size() &&
				xml.compare(lt + 1, 4, "Item") == 0 &&
				is_tag_boundary(xml[lt + 5]))
			{
				bool nestedSelf = false;
				const size_t after = find_tag_end(xml, lt, nestedSelf);
				if (after == std::string::npos)
					return std::string::npos;
				if (!nestedSelf)
					++depth;
				pos = after;
				continue;
			}
			if (starts_with_at(xml, lt, "</Item>"))
			{
				--depth;
				pos = lt + 7;
				continue;
			}
			pos = lt + 1;
		}
		return depth == 0 ? pos : std::string::npos;
	}

	std::string extract_key_tag(const std::string& itemXml, const char* keyTag)
	{
		const size_t tagLen = std::strlen(keyTag);
		size_t pos = 0;
		while (pos < itemXml.size())
		{
			const size_t lt = itemXml.find('<', pos);
			if (lt == std::string::npos)
				return {};
			if (starts_with_at(itemXml, lt, "<!--"))
			{
				const size_t next = skip_comment(itemXml, lt);
				if (next == std::string::npos)
					return {};
				pos = next;
				continue;
			}
			if (lt + 1 + tagLen < itemXml.size() &&
				itemXml.compare(lt + 1, tagLen, keyTag) == 0 &&
				is_tag_boundary(itemXml[lt + 1 + tagLen]))
			{
				bool selfClosing = false;
				const size_t afterOpen = find_tag_end(itemXml, lt, selfClosing);
				if (afterOpen == std::string::npos || selfClosing)
					return {};
				const std::string closeTag = std::string("</") + keyTag + ">";
				const size_t closePos = itemXml.find(closeTag, afterOpen);
				if (closePos == std::string::npos)
					return {};
				return lower_copy(trim_copy(itemXml.substr(afterOpen, closePos - afterOpen)));
			}
			pos = lt + 1;
		}
		return {};
	}

	std::string extract_attr(const std::string& header, const char* attr)
	{
		const std::string needle = std::string(attr) + "=";
		const size_t p = header.find(needle);
		if (p == std::string::npos)
			return {};
		const size_t start = p + needle.size();
		size_t end = start;
		while (end < header.size() && !std::isspace(static_cast<unsigned char>(header[end])) &&
			header[end] != ']')
			++end;
		return lower_copy(header.substr(start, end - start));
	}

	struct Segment
	{
		size_t start = 0;
		size_t end = 0;
		bool managed = false;
		std::string key;
	};

	bool scan_section_segments(const std::string& xml, size_t bodyStart, size_t bodyEnd,
		const char* keyTag, std::vector<Segment>& out)
	{
		out.clear();
		size_t pos = bodyStart;
		while (pos < bodyEnd)
		{
			const size_t lt = xml.find('<', pos);
			if (lt == std::string::npos || lt >= bodyEnd)
				break;

			if (starts_with_at(xml, lt, kBeginPrefix))
			{
				const size_t headerEnd = xml.find("-->", lt);
				if (headerEnd == std::string::npos || headerEnd >= bodyEnd)
					return false;
				const size_t endMarker = xml.find(kEndMarker, headerEnd + 3);
				if (endMarker == std::string::npos || endMarker >= bodyEnd)
					return false;

				const std::string header = xml.substr(lt, headerEnd - lt);
				std::string key = extract_attr(header, "key");
				const size_t segEnd = endMarker + std::strlen(kEndMarker);
				if (key.empty())
					key = extract_key_tag(xml.substr(headerEnd + 3, endMarker - (headerEnd + 3)), keyTag);
				out.push_back({ lt, segEnd, true, key });
				pos = segEnd;
				continue;
			}

			if (starts_with_at(xml, lt, "<!--"))
			{
				const size_t next = skip_comment(xml, lt);
				if (next == std::string::npos || next > bodyEnd)
					return false;
				pos = next;
				continue;
			}

			if (lt + 5 < bodyEnd &&
				xml.compare(lt + 1, 4, "Item") == 0 &&
				is_tag_boundary(xml[lt + 5]))
			{
				const size_t itemEnd = find_item_end(xml, lt);
				if (itemEnd == std::string::npos || itemEnd > bodyEnd)
					return false;
				const std::string key = extract_key_tag(xml.substr(lt, itemEnd - lt), keyTag);
				out.push_back({ lt, itemEnd, false, key });
				pos = itemEnd;
				continue;
			}

			pos = lt + 1;
		}
		return true;
	}

	std::string detect_line_ending(const std::string& xml)
	{
		return xml.find("\r\n") != std::string::npos ? "\r\n" : "\n";
	}

	std::string detect_indent(const std::string& xml, size_t itemStart)
	{
		size_t lineStart = itemStart;
		while (lineStart > 0 && xml[lineStart - 1] != '\n' && xml[lineStart - 1] != '\r')
			--lineStart;
		for (size_t i = lineStart; i < itemStart; ++i)
		{
			if (xml[i] != ' ' && xml[i] != '\t')
				return "    ";
		}
		const std::string indent = xml.substr(lineStart, itemStart - lineStart);
		return indent.empty() ? "    " : indent;
	}

	std::string normalize_newlines(const std::string& text, const std::string& eol)
	{
		std::string out;
		out.reserve(text.size());
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] == '\r')
			{
				if (i + 1 < text.size() && text[i + 1] == '\n')
					++i;
				out += eol;
			}
			else if (text[i] == '\n')
			{
				out += eol;
			}
			else
			{
				out.push_back(text[i]);
			}
		}
		return out;
	}

	std::string make_managed_block(const std::string& pack, const std::string& key,
		const std::string& itemXml, const std::string& indent, const std::string& eol)
	{
		std::string out;
		out += "<!-- [ZeroIV:begin pack=" + sanitize_marker_value(pack) +
			" key=" + sanitize_marker_value(key) + "] -->" + eol;
		out += indent + normalize_newlines(trim_copy(itemXml), eol) + eol;
		out += indent + kEndMarker;
		return out;
	}

	struct DesiredItem
	{
		std::string pack;
		std::string key;
		std::string itemXml;
	};

	std::unordered_map<std::string, std::string> index_section_items(
		const std::string& xml, const char* containerTag, const char* keyTag)
	{
		std::unordered_map<std::string, std::string> map;
		size_t bodyStart = 0;
		size_t bodyEnd = 0;
		if (!find_section(xml, containerTag, bodyStart, bodyEnd))
			return map;
		std::vector<Segment> segs;
		if (!scan_section_segments(xml, bodyStart, bodyEnd, keyTag, segs))
			return map;
		for (const auto& seg : segs)
		{
			if (!seg.managed && !seg.key.empty() && map.find(seg.key) == map.end())
				map.emplace(seg.key, xml.substr(seg.start, seg.end - seg.start));
		}
		return map;
	}

	bool reconcile_section(std::string& modsXml, const metacombine::StockXmlLoader& loadStock,
		std::string& cachedStockXml, bool& stockLoaded,
		const std::vector<metacombine::Source>& sources,
		const char* containerTag, const char* keyTag,
		metacombine::Stats& stats, std::string& error)
	{
		size_t bodyStart = 0;
		size_t bodyEnd = 0;
		if (!find_section(modsXml, containerTag, bodyStart, bodyEnd))
			return true;

		std::vector<Segment> segs;
		if (!scan_section_segments(modsXml, bodyStart, bodyEnd, keyTag, segs))
		{
			error = std::string("malformed XML inside <") + containerTag + ">";
			return false;
		}

		// Build desired items from active combine_data sources (last source wins on conflict).
		std::vector<std::string> desiredOrder;
		std::unordered_map<std::string, DesiredItem> desiredMap;
		for (const auto& src : sources)
		{
			size_t sStart = 0;
			size_t sEnd = 0;
			if (!find_section(src.xml, containerTag, sStart, sEnd))
				continue;
			std::vector<Segment> srcSegs;
			if (!scan_section_segments(src.xml, sStart, sEnd, keyTag, srcSegs))
				continue;
			for (const auto& seg : srcSegs)
			{
				if (seg.key.empty())
					continue;
				const std::string rawItem = src.xml.substr(seg.start, seg.end - seg.start);
				auto it = desiredMap.find(seg.key);
				if (it == desiredMap.end())
				{
					desiredOrder.push_back(seg.key);
					desiredMap.emplace(seg.key, DesiredItem{ src.pack, seg.key, rawItem });
				}
				else
				{
					it->second = DesiredItem{ src.pack, seg.key, rawItem };
				}
			}
		}

		bool hasManaged = false;
		bool needsStock = false;
		for (const auto& seg : segs)
		{
			if (!seg.managed)
				continue;
			hasManaged = true;
			if (!seg.key.empty() && desiredMap.find(seg.key) == desiredMap.end())
				needsStock = true;
		}

		if (!hasManaged && desiredOrder.empty())
			return true;

		std::unordered_map<std::string, std::string> stockMap;
		if (needsStock)
		{
			if (!stockLoaded)
			{
				std::string stockErr;
				if (loadStock && loadStock(cachedStockXml, stockErr))
					stockLoaded = true;
				else
					cachedStockXml.clear();
			}
			if (!cachedStockXml.empty())
				stockMap = index_section_items(cachedStockXml, containerTag, keyTag);
		}

		const std::string eol = detect_line_ending(modsXml);
		std::string sectionIndent = "    ";
		for (const auto& seg : segs)
		{
			if (!seg.managed)
			{
				sectionIndent = detect_indent(modsXml, seg.start);
				break;
			}
		}

		std::set<std::string> emitted;
		std::string newBody;
		newBody.reserve((bodyEnd - bodyStart) + desiredOrder.size() * 512);

		size_t cursor = bodyStart;
		for (const auto& seg : segs)
		{
			if (seg.managed)
			{
				auto it = desiredMap.find(seg.key);
				if (it != desiredMap.end() && emitted.insert(seg.key).second)
				{
					newBody.append(modsXml, cursor, seg.start - cursor);
					const std::string indent = detect_indent(modsXml, seg.start);
					const std::string block = make_managed_block(
						it->second.pack, it->second.key, it->second.itemXml, indent, eol);
					if (modsXml.compare(seg.start, seg.end - seg.start, block) != 0)
						++stats.replaced;
					newBody += block;
					stats.hasManagedBlocks = true;
				}
				else
				{
					// Mod removed (or duplicate managed block): restore from stock or drop.
					auto stockIt = stockMap.find(seg.key);
					if (stockIt != stockMap.end())
					{
						newBody.append(modsXml, cursor, seg.start - cursor);
						newBody += normalize_newlines(stockIt->second, eol);
						++stats.restored;
					}
					else
					{
						// Drop whitespace before the deleted block up to the preceding newline.
						std::string gap = modsXml.substr(cursor, seg.start - cursor);
						const size_t lastNl = gap.find_last_of("\r\n");
						if (lastNl != std::string::npos)
							gap.resize(lastNl + 1);
						else
							gap.clear();
						newBody += gap;
						// Also skip trailing spaces/one newline right after the dropped marker.
						size_t after = seg.end;
						while (after < bodyEnd && (modsXml[after] == ' ' || modsXml[after] == '\t'))
							++after;
						if (after < bodyEnd && modsXml[after] == '\r')
							++after;
						if (after < bodyEnd && modsXml[after] == '\n')
							++after;
						cursor = after;
						++stats.dropped;
						continue;
					}
				}
				cursor = seg.end;
				continue;
			}

			// Unmarked item: replace in-place if a combine_data source overrides this key.
			if (!seg.key.empty())
			{
				auto it = desiredMap.find(seg.key);
				if (it != desiredMap.end() && emitted.insert(seg.key).second)
				{
					newBody.append(modsXml, cursor, seg.start - cursor);
					const std::string indent = detect_indent(modsXml, seg.start);
					newBody += make_managed_block(
						it->second.pack, it->second.key, it->second.itemXml, indent, eol);
					++stats.replaced;
					stats.hasManagedBlocks = true;
					cursor = seg.end;
					continue;
				}
			}

			newBody.append(modsXml, cursor, seg.end - cursor);
			cursor = seg.end;
		}
		newBody.append(modsXml, cursor, bodyEnd - cursor);

		// Append brand-new keys right before </Container>.
		std::string additions;
		for (const auto& key : desiredOrder)
		{
			if (emitted.count(key))
				continue;
			const auto& item = desiredMap.at(key);
			additions += sectionIndent + make_managed_block(
				item.pack, item.key, item.itemXml, sectionIndent, eol) + eol;
			++stats.added;
			stats.hasManagedBlocks = true;
		}

		if (!additions.empty())
		{
			// Insert additions before the closing tag's leading indentation.
			size_t insertAt = newBody.size();
			while (insertAt > 0 && (newBody[insertAt - 1] == ' ' || newBody[insertAt - 1] == '\t'))
				--insertAt;
			if (insertAt > 0 && newBody[insertAt - 1] != '\n' && newBody[insertAt - 1] != '\r')
				additions = eol + additions;
			newBody.insert(insertAt, additions);
		}

		modsXml.replace(bodyStart, bodyEnd - bodyStart, newBody);
		return true;
	}
}

namespace metacombine
{
	bool HasManagedMarkers(const std::string& xml)
	{
		return xml.find(kBeginPrefix) != std::string::npos;
	}

	bool ReconcileVehiclesMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error)
	{
		outXml = modsXml;
		stats = {};
		std::string stockXml;
		bool stockLoaded = false;

		if (!reconcile_section(outXml, loadStock, stockXml, stockLoaded, sources,
			"InitDatas", "modelName", stats, error))
			return false;

		if (!reconcile_section(outXml, loadStock, stockXml, stockLoaded, sources,
			"txdRelationships", "child", stats, error))
			return false;

		if (!stats.hasManagedBlocks)
			stats.hasManagedBlocks = HasManagedMarkers(outXml);
		return true;
	}

	bool ReconcileHandlingMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error)
	{
		outXml = modsXml;
		stats = {};
		std::string stockXml;
		bool stockLoaded = false;

		if (!reconcile_section(outXml, loadStock, stockXml, stockLoaded, sources,
			"HandlingData", "handlingName", stats, error))
			return false;

		if (!stats.hasManagedBlocks)
			stats.hasManagedBlocks = HasManagedMarkers(outXml);
		return true;
	}

	bool ReconcileVehicleLayoutsMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error)
	{
		static const char* const kLayoutSections[] = {
			"AnimRateSets",
			"ClipSetMaps",
			"VehicleCoverBoundOffsetInfos",
			"BicycleInfos",
			"POVTuningInfos",
			"EntryAnimVariations",
			"VehicleExtraPointsInfos",
			"DrivebyWeaponGroups",
			"VehicleDriveByAnimInfos",
			"VehicleDriveByInfos",
			"VehicleSeatInfos",
			"VehicleSeatAnimInfos",
			"VehicleEntryPointInfos",
			"VehicleEntryPointAnimInfos",
			"VehicleExplosionInfos",
			"VehicleLayoutInfos",
			"VehicleScenarioLayoutInfos",
			"SeatOverrideAnimInfos",
			"InVehicleOverrideInfos",
			"FirstPersonDriveByLookAroundData",
		};

		outXml = modsXml;
		stats = {};
		std::string stockXml;
		bool stockLoaded = false;

		for (const char* section : kLayoutSections)
		{
			if (!reconcile_section(outXml, loadStock, stockXml, stockLoaded, sources,
				section, "Name", stats, error))
				return false;
		}

		if (!stats.hasManagedBlocks)
			stats.hasManagedBlocks = HasManagedMarkers(outXml);
		return true;
	}
}
