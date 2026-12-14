# Tutorial: your first simulation

Kind: tutorial. Time: about 10 minutes. You need: HEM installed (see the
[README](../../README.md#install)).

In this tutorial you open an example scene, run it, and look at the field and a probe
signal. You also run the same scene from the command line. You learn where the main controls
are; the [design guide](../../DESIGN.md) explains each one in detail.

## 1. Open an example

1. Start HEM. The start screen opens.
2. Under the examples, select the **Metal cavity** card (in the Resonators group).

   HEM loads `examples/pec_cavity.json`: a 200 mm × 150 mm × 100 mm metal box with a
   current source and a probe inside.

The working area shows a slice through the field. The Scene panel on the left lists the
objects, the source and the probe.

## 2. Run it

1. Press Space, or select **Simulation ▸ Run / Pause**.

   The status line shows the step count rising, and the slice shows the field filling the
   box.
2. Press Space again to pause.

## 3. Look at the results

1. Look at the probe plot in the Probes panel. It shows the field at the probe over
   time. The resonances of the box set how the signal rings.
2. Select **Display ▸ Component** and pick another field component. The slice redraws.
3. Select **View ▸ 3D** to see the box and the field as a volume. Drag to turn it.

## 4. Run the same scene from the command line

1. Open a terminal. `hem-cli` and the example scenes come with every package: on macOS they
   are in `/Applications/HEM.app/Contents/MacOS` and
   `/Applications/HEM.app/Contents/Resources/examples`; in the Windows and Linux packages
   they sit next to `hem`.
2. Run the scene on the CPU reference solver, with the path of the example:

   ```sh
   hem-cli run path/to/examples/pec_cavity.json --cpu --steps 2000 -o probes.csv
   ```

3. Open `probes.csv`. It has one column per probe component and one row per time step.

## What you did

You opened, ran and inspected a simulation in the app, and ran it headless. Next:

- To drive HEM from an AI agent, follow [your first agent session](first-agent-session.md).
- To change the scene, see the [scene format reference](../scene-format.md).
- To learn how the solver works, read the [numerics explanation](../numerics.md).
