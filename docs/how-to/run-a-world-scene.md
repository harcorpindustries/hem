# How to run a multiphysics scene headless

Kind: how-to guide. Goal: run a scene with world modules (heat, acoustics, fluid) from the
command line, change options without editing the file, and save probe values and a
checkpoint.

1. Pick a scene with a `world` section, for example `examples/world/heat_board.json`.
2. Run it to a time in seconds:

   ```sh
   hem-cli world examples/world/heat_board.json --until 600
   ```

   HEM prints each field's minimum, maximum and mean and each module's energy budget.
3. To change options for this run only, add `--set PATH=VALUE` (any scene property by its
   path) or a module flag such as `--heat-scheme crank_nicolson`.
4. To record a value at a point, add `--probe FIELD@X,Y,Z` and `-o values.csv`. Positions are
   in metres.
5. To stop and continue later, add `--save-checkpoint run.ckpt`, then resume with
   `--load-checkpoint run.ckpt`.

Example with all of these:

```sh
hem-cli world examples/world/heat_board.json --until 600 --heat-scheme crank_nicolson \
    --set physics/heat/sources/0/power=5 --ambient 308 \
    --probe heat.T@0.03,0.03,0.0046 -o chip.csv --save-checkpoint board.ckpt
```

`hem-cli --help` lists every flag. How the modules couple and step is explained in
[the world engine](../world.md).
