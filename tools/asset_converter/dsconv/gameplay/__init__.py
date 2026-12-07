"""Gameplay data of a map, extracted from the player's own Dark Souls Remastered files.

Data only: event scripts (EMEVD), talk scripts (ESD), map layout (MSB), GameParam rows and text
(FMG) are decoded with soulstruct and the project's existing readers (`gameparam`, `coords`,
`character.parse_tae_ds1`), then written as JSON with provenance on every record. Nothing here runs
gameplay; the runtime keeps its own state (`ProgressionState`, the boss controller, the AI).

Modules:
- `sources`: game files used, their SHA-256, tool versions, FMG text tables
- `event_data`: EMEVD -> EVS (soulstruct) -> facts per event (calls, typed arguments, slots, guards)
- `dialogue_data`: talk ESD -> states, transitions, commands; TalkParam conversation rows
- `item_data`: item lots and their rows, MSB treasures, goods rows, ObjActParam requirements
- `npc_data`: MSB characters with NpcParam / NpcThinkParam / CharaInitParam, TAE attack windows
- `asylum`: the Undead Asylum datasets; every statement is checked against the decoded sources
- `asylum_progression`: the Asylum progression graph (areas, connections, nodes with evidence)
- `validate`: progression graph validator (data only)
- `extract`: command line

Provenance labels (`provenance.label` of a record):
- CONFIRMED: read directly from a source record (a param field, an MSB field, an event instruction)
- DERIVED: computed from confirmed values by a stated rule (coordinate conversion, slot flag ids)
- INFERRED: an interpretation of confirmed values that the files do not state (what a flag means)
- UNKNOWN: not determinable from the files; the field is null, never guessed
"""

SCHEMA = "ds-gameplay-data/1"
LABELS = ("CONFIRMED", "DERIVED", "INFERRED", "UNKNOWN")
