class CfgPatches
{
	class NoBuildZone
	{
		units[] = {};
		weapons[] = {};
		requiredVersion = 0.1;
		requiredAddons[] =
		{
			"DZ_Data",
			"DZ_Scripts"
		};
	};
};

class CfgMods
{
	class NoBuildZone
	{
		dir = "NoBuildZone";
		name = "NoBuildZone";
		type = "mod";
		dependencies[] = { "Game", "World", "Mission" };

		class defs
		{
			class gameScriptModule
			{
				value = "";
				files[] = { "NoBuildZone/scripts/3_Game" };
			};
			class worldScriptModule
			{
				value = "";
				files[] = { "NoBuildZone/scripts/4_World" };
			};
			class missionScriptModule
			{
				value = "";
				files[] = { "NoBuildZone/scripts/5_Mission" };
			};
		};
	};
};
