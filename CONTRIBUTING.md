# Contributing

Pull requests are welcome.

1. Fork, make a branch, open a pull request against `main`.
2. Build and run all tests with one command (Windows, Visual Studio with C++):

   ```powershell
   powershell -ExecutionPolicy Bypass -File build.ps1
   ```

3. A change to the sound needs a before/after audio example in the pull request. Use only audio you
   have the right to share, and do not commit it to the repository.
4. No new dependencies without saying why. No network access from the plugins.

Releases are built and signed by the maintainer. Installed copies update themselves with
administrator rights, so every change is read before it is merged, and changes to `installer/`,
`release.ps1`, `build.ps1` or `CMakeLists.txt` get extra care.

By contributing you agree that your contribution is licensed under the AGPL-3.0 (see `LICENSE`).
