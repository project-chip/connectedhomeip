# SCM1612S SDK bring-up target

Build from the Matter checkout using the SCM1612S toolchain and the initialized
EasyLink SDK.

```sh
scripts/build/build_examples.py --target senscomm-scm1612s-all-clusters build
```

The SCM1612S example in the Matter 1.3 source had an empty active entry point.
This target reproduces that compile/link check. The upstream all-clusters app
has its own Matter server and data model.
