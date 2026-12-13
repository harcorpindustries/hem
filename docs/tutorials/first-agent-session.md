# Tutorial: your first agent session

Kind: tutorial. Time: about 10 minutes. You need: HEM installed and an AI client that
supports the Model Context Protocol (MCP, [MCP 2026-07-28](../standards.md#mcp)).

In this tutorial you connect an AI client to `hem-mcp`, ask it to open and run an example,
and read the results. The [MCP reference](../mcp.md) lists every tool.

## 1. Connect the client

1. In a terminal, print the configuration for your install:

   ```sh
   hem-mcp --print-config
   ```

2. Add the printed `"hem"` entry to your client's MCP server list, then restart the client.
3. Ask the client which tools HEM offers. It lists tools such as `scene_open`, `run` and
   `probes`.

## 2. Open and check an example

1. Ask: "Open the HEM example `pec_cavity.json` and summarise the scene."

   The client calls the scene tools and describes the metal box, the source and the probe.
2. Ask: "Check the scene before running it."

   The client calls `scene_check` and reports any problems. The example has none.

## 3. Run it and read the results

1. Ask: "Run 2000 steps on the CPU and show me the probe signal."

   The client starts a job, waits for it and reads the probe values. Many clients also show
   the picture of the field that the run returns.
2. Ask: "At what frequencies does the cavity resonate?"

   The client reads the probe spectrum and names the peaks.

## What you did

You connected an agent to HEM and ran a simulation through it, with the same operations the
app uses. Next:

- To let an agent work on the scene that is open in the app, see "Working on the scene open
  in the app" in the [MCP reference](../mcp.md).
- To change limits, paging and the HTTP transport, see the options in the
  [MCP reference](../mcp.md).
