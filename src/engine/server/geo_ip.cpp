#include "geo_ip.h"

#include <base/system.h>
#include <teeother/tools/geolite2pp/GeoLite2PP.hpp>
#include <teeother/tools/geolite2pp/GeoLite2PP_error_category.hpp>
#include <memory>

namespace
{
	std::unique_ptr<GeoLite2PP::DB> gs_pDatabase;
}

void CGeoIP::init(const std::string& db_path)
{
	if(gs_pDatabase)
		return;

	try
	{
		gs_pDatabase = std::make_unique<GeoLite2PP::DB>(db_path);
	}
	catch(const std::system_error& Error)
	{
		dbg_msg("geolite2pp", "System error: %s", Error.what());
	}
}

std::string CGeoIP::getData(const std::string& field, const std::string& ip_address)
{
	if(!gs_pDatabase || ip_address.empty())
		return {};

	try
	{
		const auto Fields = gs_pDatabase->get_all_fields(ip_address);
		if(const auto It = Fields.find(field); It != Fields.end())
			return It->second;
	}
	catch(const std::exception& Error)
	{
		dbg_msg("geolite2pp", "Lookup failed: %s", Error.what());
	}
	return {};
}

void CGeoIP::close()
{
	gs_pDatabase.reset();
}
