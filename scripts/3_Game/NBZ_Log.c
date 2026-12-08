// ============================================================================
// NBZ_Log.c - 3_Game
// RPT logging helpers. Every line is prefixed so the test checklist can grep it.
// ============================================================================

class NBZ_Log
{
	static void Info(string message)
	{
		Print("[NoBuildZone] " + message);
	}

	static void Warn(string message)
	{
		Print("[NoBuildZone][WARN] " + message);
	}

	static void Error(string message)
	{
		Print("[NoBuildZone][ERROR] " + message);
	}

	static string BoolText(bool value)
	{
		if (value)
			return "true";
		return "false";
	}
}
