---
name: dune-environment
description: Activate and use a DUNE DAQ development work area for building and testing packages.
---

# DUNE DAQ development environment

Use this workflow when building or testing code in a DUNE DAQ work area.

## Activate the environment

1. Start a new Bash shell.
2. Change to the work area root, the directory containing `env.sh`. Sourcing it from
   outside the work area can prevent `dbt-workarea-env` from finding the project.
3. Source the script so its environment changes remain in the current shell:

   ```bash
   source ./env.sh
   ```

The script loads the DUNE DAQ development tools and the work area's package
environment. It requires the configured DUNE DAQ software area and its
dependencies to be available on the host.

## Build and test

Build and install changes into the work area with `dbt-build`. From its root:

```bash
dbt-build -j2
```

For example, to run the `dfmodules` DFO tests after building:

```bash
cd build
./dfmodules/unittest/DFOModule_test
```

Use `dbt-build` rather than only building a Ninja target: tests load DAQ
plugins from the work area's install directory, so an uninstalled build can
silently test an older plugin. `dbt-build --unittest dfmodules` builds and
runs the package's unit tests.

Run package tests from the build directory when they load configuration files
using work-area-relative paths. To run one Boost.Test case, append a filter:

```bash
./dfmodules/unittest/DFOModule_test --run_test=DFOModule_test/<case-name>
```

Each new shell needs the environment sourced again. If the activation script
reports that it cannot find the work area, check the current directory and
source `env.sh` from the work area root.
