#pragma once

#include <functional>
#include <string>
#include <vector>

// Merges FiveM resource vehicles.meta and handling.meta entries into the
// mods/update/update.rpf XML files using standard XML comment markers so:
//   1. GTA V's rage::parManager sees zero unknown XML attributes.
//   2. Player/OpenIV edits to unrelated entries in mods/update/update.rpf are preserved.
//   3. Removing a combine_data resource restores replaced vanilla entries from the
//      stock update.rpf (lazy-loaded only when needed) and deletes add-on entries.
namespace metacombine
{
	struct Source
	{
		std::string pack;
		std::string xml;
	};

	struct Stats
	{
		int added = 0;
		int replaced = 0;
		int restored = 0;
		int dropped = 0;
		bool hasManagedBlocks = false;
	};

	using StockXmlLoader = std::function<bool(std::string& outXml, std::string& error)>;

	bool HasManagedMarkers(const std::string& xml);

	bool ReconcileVehiclesMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error);

	bool ReconcileHandlingMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error);

	bool ReconcileVehicleLayoutsMeta(const std::string& modsXml, const StockXmlLoader& loadStock,
		const std::vector<Source>& sources, std::string& outXml, Stats& stats, std::string& error);
}
