# A module that depends on bedrock

Uses bedrock as another project does: each library, the toolchain, the lint and
a proof. Bazel treats a dependency differently from the root module, so what
works in bedrock's own build can be refused here.

```bash
cd test/other_module
bazel test //...
```
