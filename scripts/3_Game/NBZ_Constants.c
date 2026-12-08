// ============================================================================
// NBZ_Constants.c - 3_Game
// Shared constants, enums and limits. No 4_World types here.
// ============================================================================

enum NBZ_EShape
{
	CIRCLE = 0,
	POLYLINE = 1,
	POLYGON = 2
}

enum NBZ_ERpc
{
	S2C_SNAPSHOT_BEGIN = 78421000,
	S2C_SNAPSHOT_CHUNK = 78421001,
	S2C_SNAPSHOT_END = 78421002,
	C2S_REQUEST_SYNC = 78421003,
	C2S_ADMIN_REQUEST = 78421004,
	S2C_ADMIN_RESULT = 78421005,
	S2C_NOTIFY_DENIED = 78421006
}

enum NBZ_EAdminOp
{
	UPSERT = 0,
	REMOVE = 1,
	RELOAD = 2,
	LIST = 3,
	CIRCLE = 4,
	SELFTEST = 5
}

class NBZ_Limits
{
	static const int PROTOCOL = 1;

	static const int MAX_ZONES = 2000;
	static const int MAX_VERTICES = 512;
	static const int MAX_ID_LEN = 64;
	static const int MAX_NAME_LEN = 128;

	static const float MAX_COORD_PAD = 1000.0;
	static const float MAX_RADIUS = 5000.0;
	static const float MIN_RADIUS = 0.001;
	static const float BOUNDARY_EPS = 0.001;

	static const int CHUNK_MAX_ZONES = 32;
	static const int CHUNK_MAX_BYTES = 8192;

	static const int ADMIN_MAX_BYTES = 16384;
	static const int ADMIN_MIN_INTERVAL_MS = 500;
	static const int ADMIN_MAX_POINTS = 512;

	static const int MAX_FILE_BYTES = 67108864;

	static const int MAX_CELLS_PER_SHAPE = 4096;
	static const int DEFAULT_CELL_METERS = 128;
	static const int MIN_CELL_METERS = 32;
	static const int MAX_CELL_METERS = 2048;

	static const int NOTIFY_INTERVAL_MS = 2000;
	static const int SYNC_REQUEST_INTERVAL_MS = 5000;
}
