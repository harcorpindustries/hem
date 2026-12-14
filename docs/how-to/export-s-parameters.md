# How to export S-parameters

Kind: how-to guide. Goal: get a Touchstone ([Touchstone 2.1](../standards.md#touchstone)) file and a CSV ([RFC 4180](../standards.md#csv)) of a scene's S-parameters
([Kurokawa 1965](../standards.md#s-parameters)).

The scene needs at least one port with a waveform, and an enabled `sparams` sweep
(`start`, `stop` in Hz and `points`). See [sparams](../scene-format.md#sparams).

## From the command line

1. Run the sweep:

   ```sh
   hem-cli sparams scene.json --out-dir out
   ```

   Add `--cpu` to use the CPU reference solver.
2. Open the results in `out`:
   - `sparams.sNp` (N is the number of ports): Touchstone version 2 ([Touchstone 2.1](../standards.md#touchstone)).
   - `sparams.csv`: one row per frequency.

## In the app

1. Open the scene, then select **Simulation ▸ Run / Cancel S-parameter sweep**.
2. When the sweep ends, select **File ▸ Export ▸ S-parameters Touchstone** or
   **S-parameters .csv**, and choose where to save the file.

## Through MCP

Ask your agent to run the sweep and export it. The agent uses the same operations (see the
[MCP reference](../mcp.md) ([MCP 2026-07-28](../standards.md#mcp))).
