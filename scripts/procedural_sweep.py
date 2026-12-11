"""Paired procedural study with preset seeds, horizon and populations."""
import argparse
import csv
import io
import subprocess
import tempfile
from pathlib import Path


MAPS = ("hospital", "bunker", "evolution")
SEEDS = (1, 2, 3)


def cases():
    for map_name in MAPS:
        for seed in SEEDS:
            for hazards in (0, 1):
                for mixed in (0, 1):
                    yield map_name, seed, hazards, mixed, "full"
            yield map_name, seed, 0, 0, "no-floor-signs"


def study(binary, prefix):
    with tempfile.TemporaryDirectory() as tmp, (
        prefix.with_name(prefix.name + "-runs.csv").open("w", newline="")
    ) as runs, (
        prefix.with_name(prefix.name + "-agents.csv").open("w", newline="")
    ) as roster:
        run_writer = roster_writer = None
        profiles = Path(tmp) / "profiles.csv"
        for name, seed, hazards, mixed, variant in cases():
            output = subprocess.check_output(
                [
                    str(binary), "--map", name, "--seed", str(seed),
                    "--people", "36", "--strategy", "both", "--vision", "18",
                    "--employees", str(35 * mixed), "--visitors", str(35 * mixed),
                    "--hazards", str(hazards), "--ticks", "1800", "--alarm", "50",
                    "--landmarks", str(int(variant == "full")), "--profile", "1",
                    "--agents", str(profiles),
                ],
                text=True,
            )
            pair = list(csv.DictReader(io.StringIO(output)))
            if len(pair) != 2 or pair[0]["topology"] != pair[1]["topology"]:
                raise RuntimeError(f"Different topology in A/B: {name}, {seed}")
            for row in pair:
                record = {"variant": variant, **row}
                if run_writer is None:
                    run_writer = csv.DictWriter(runs, fieldnames=record)
                    run_writer.writeheader()
                run_writer.writerow(record)
            with profiles.open() as stream:
                for agent in csv.DictReader(stream):
                    record = {"map": name, "seed": seed, "hazards": hazards,
                              "mixed": mixed, "variant": variant, **agent}
                    if roster_writer is None:
                        roster_writer = csv.DictWriter(roster, fieldnames=record)
                        roster_writer.writeheader()
                    roster_writer.writerow(record)
            runs.flush()
            roster.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("prefix", type=Path)
    args = parser.parse_args()
    study(args.binary.resolve(), args.prefix)
