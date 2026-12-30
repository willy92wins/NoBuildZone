# NoBuildZone

NoBuildZone is a source project for a DayZ mod that blocks base building and object placement inside configurable zones. It has server and client components: load the mod on the server and on every client. It is not a server-only mod.

The repository contains source and documentation, with no published GitHub releases. Native acceptance and production readiness remain to be verified.

## Installation

Install from source using your DayZ mod build and packaging workflow. The server and clients must run compatible NoBuildZone builds. See [TESTING](docs/TESTING.md) for the current verification procedure; it loads the mod on both the DayZDiag client and server with `-filePatching` and does not use DIAG instant build.

## Configuration

Runtime files live in `NoBuildZone/` inside the server profile. The test layout uses `.server/<instance>/server-profiles/NoBuildZone/`.

- `settings.json` holds server settings and the `admins` list of Steam64 IDs. Example: [examples/settings.json](examples/settings.json).
- `zones_<world>.json` is the persistent zone configuration for the active world. Example: [examples/zones_example.json](examples/zones_example.json). The zone schema is in [docs/PLAN.md](docs/PLAN.md) §4.

Zones can be circles, polylines with a width, or polygons. The packaged ChernarusPlus default consists of polygons covering the coast and islands.

## Administration

Administrative changes use chat commands in the `/nbz` namespace. There is no admin GUI. Administrative operations are intended for Steam64 IDs configured in `admins`; the acceptance plan includes checking non-admin denial and unchanged zone files.

For example, the acceptance plan exercises `/nbz circle 50` to create a 50 m circle at the admin's position. `LIST` output is capped at 3,500 characters. Design and implementation details are in [docs/PLAN.md](docs/PLAN.md) and [docs/IMPL_NOTES.md](docs/IMPL_NOTES.md).

## Packaged defaults and first start

On first start for a world, the server uses `NoBuildZone/zones_<world>.json` if it exists. Otherwise it attempts to copy the packaged default `NoBuildZone/defaults/zones_<world>.json` into the profile; see [defaults/README.md](defaults/README.md). The ChernarusPlus package is `zones_chernarusplus.json`, covering only the coast and islands. Existing profile files take precedence over packaged defaults; retain and back up your configured zones when updating.

If no packaged default exists for the world, or the packaged file cannot be read, the server logs a warning and creates an empty profile zone file. Reading a packaged default from the PBO still requires validation on a dedicated server. Check the server RPT for confirmation that the profile file was seeded from the packaged default or that the default was not readable; do not assume the default is active otherwise.
