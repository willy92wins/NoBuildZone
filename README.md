# NoBuildZone

DayZ server mod that blocks base building and object placement inside configurable no-build zones.

- Zones are circles and lines (polylines with a width), defined in a server JSON file or edited in-game through an admin UI.
- The block hooks the vanilla base classes, so modded kits, placeables and buildables that inherit from them are covered too.
- Designed for minimal performance impact: spatial grid lookup, checks only on placement/build events.

Ships with a default zone file for Chernarus.

> Status: planning. See `docs/` once the plan lands.
