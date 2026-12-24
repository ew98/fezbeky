#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Shows when each phase of a build began and how long it took. build.sh runs it by itself.

    build_profile.py PHASES BUILD_FOLDER

PHASES is the file the phases were marked in. Beside it are PHASES.ninja, Ninja's log from before
the build, and PHASES.tests.xml if tests were run. The report goes beside them too, as .txt.
"""
import datetime
import pathlib
import re
import sys
import xml.etree.ElementTree

KEPT = 10  # reports
SHOWN = 10  # lines of each list


class BuildProfile:
    def __init__(self, phases, build):
        self.phases = phases
        self.build = build
        lines = [line.split("\t") for line in phases.read_text().splitlines()]
        self.marks = [(float(time), name) for time, name in lines]

    def report(self):
        out = self.timeline() + self.libraries() + self.steps() + self.tests()
        return "\n".join(out) + "\n"

    def timeline(self):
        began, ended = self.marks[0][0], self.marks[-1][0]
        out = [f"Build phases, {datetime.datetime.fromtimestamp(began):%Y-%m-%d}", "",
               f"  {'Began':<14}{'Took':>10}  Phase"]
        for (time, name), (following, _) in zip(self.marks, self.marks[1:]):
            out.append(f"  {self.clock(time):<14}{self.took(following - time):>10}  {name}")
        return out + [f"  {self.clock(ended):<14}{self.took(ended - began):>10}  Total"]

    def libraries(self):
        """vcpkg says how long each library took, if it had to build or restore any."""
        log = self.build / "vcpkg-manifest-install.log"
        if not log.exists():
            return []
        units = {"us": 1e-6, "ms": 1e-3, "s": 1, "min": 60, "h": 3600}
        found = re.findall(r"^Elapsed time to handle ([^:\s]+)\S*: ([\d.]+) (us|ms|s|min|h)\b", log.read_text(), re.M)
        return self.slowest("Libraries", [(float(value) * units[unit], name) for name, value, unit in found])

    def steps(self):
        before = set(self.ninja_log(pathlib.Path(f"{self.phases}.ninja")))
        steps = {}  # one step can make several files
        for start, end, output in set(self.ninja_log(self.build / ".ninja_log")) - before:
            steps.setdefault((start, end, self.kind(output)), output)
        if not steps:
            return ["", "Compiling: nothing had changed"]
        kinds = {}
        for (start, end, kind) in steps:
            count, total = kinds.get(kind, (0, 0))
            kinds[kind] = (count + 1, total + (end - start) / 1000)
        out = ["", "Steps by kind (several run at once, so together they take longer than the phase)", ""]
        out += [f"  {self.took(total):>10}  {kind}, {count}"
                for kind, (count, total) in sorted(kinds.items(), key=lambda k: -k[1][1])]
        return out + self.slowest("Steps", [((end - start) / 1000, output) for (start, end, _), output in steps.items()])

    def tests(self):
        results = pathlib.Path(f"{self.phases}.tests.xml")
        if not results.exists():
            return []
        cases = xml.etree.ElementTree.parse(results).getroot().iter("testcase")
        return self.slowest("Tests", [(float(case.get("time")), case.get("name")) for case in cases])

    def slowest(self, title, timed):
        if not timed:
            return []
        shown = sorted(timed, reverse=True)[:SHOWN]
        heading = f"{title}, {len(timed)}" + (f", the slowest {SHOWN}" if len(timed) > SHOWN else "")
        return ["", heading, ""] + [f"  {self.took(seconds):>10}  {name}" for seconds, name in shown]

    @staticmethod
    def ninja_log(path):
        """Start and end in milliseconds since Ninja started, and the file that was made."""
        # Some files are listed with their whole path, others from the build folder.
        folder = re.compile(r"^/.*/build/[^/]+/")
        if not path.exists():
            return
        for line in path.read_text().splitlines():
            fields = line.split("\t")
            if len(fields) >= 4:
                yield int(fields[0]), int(fields[1]), folder.sub("", fields[3])

    @staticmethod
    def kind(output):
        if "autogen" in output and not output.endswith(".o"):
            return "generating Qt's signal code (moc)"
        if output.endswith(".o"):
            return "compiling"
        if output.endswith(".a") or ("." not in pathlib.Path(output).name and "CMakeFiles" not in output):
            return "linking"
        return "other generated files, such as QML"

    @staticmethod
    def clock(time):
        return f"{datetime.datetime.fromtimestamp(time):%H:%M:%S.%f}"[:-3]

    @staticmethod
    def took(seconds):
        if seconds < 60:
            return f"{seconds:.1f} s"
        minutes, seconds = divmod(round(seconds), 60)
        return f"{minutes} min {seconds:02} s" if minutes < 60 else f"{minutes // 60} h {minutes % 60:02} min"

    def save(self):
        text = self.report()
        report = self.phases.with_suffix(".txt")
        report.write_text(text)
        for old in sorted(self.phases.parent.glob("*.txt"))[:-KEPT]:
            old.unlink()
        return text, report


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    text, report = BuildProfile(pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])).save()
    print(f"\n{text}\nSaved in {report}")
