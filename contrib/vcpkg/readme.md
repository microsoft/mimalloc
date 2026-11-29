# Vcpkg support

This directory is meant to provide the sources for the official [vcpkg port]
of mimalloc, but can also be used to override the official port with
your own variant.

For example, you can edit the [`portfile.cmake`](portfile.cmake)
to check out a specific commit, version, or branch of mimalloc, or set further options.
You can install such custom port as:

```sh
$ vcpkg install "mimalloc[override]" --recurse --overlay-ports=./contrib/vcpkg
```

This will also show the correct sha512 hash if you use a custom version.
Another way is to refer to the overlay from the [vcpkg-configuration.json](https://learn.microsoft.com/en-us/vcpkg/reference/vcpkg-configuration-json) file.
See also the vcpkg [documentation](https://learn.microsoft.com/en-us/vcpkg/produce/update-package-version) for more information.


# Using mimalloc from vcpkg

When using [cmake with vcpkg](https://learn.microsoft.com/en-us/vcpkg/get_started/get-started?pivots=shell-powershell),
you can use mimalloc from the `CMakeLists.txt` as:

```cmake
find_package(mimalloc CONFIG REQUIRED)
target_link_libraries(main PRIVATE mimalloc)
```

See [`test/CMakeLists.txt](../../test/CMakeLists.txt) for more examples.


# Acknowledgements

The port is currently kept up to date by miyan (@miyanyan), @SunBlack, and Kai Pastor (@dg0yt) -- Thank you so much!

The original port for vcpkg was contributed by many people, including: Victor Romero (@vicroms), @myd7349, @PhoubeHui,
Lily (@LilyWangL), @JonLiu1993, Rémy Tassoux (@RT2Code), @wangao, Billy O'Neal (@BillyONeal), Jia Yue Hua (@jiayuehua),
Kai Pastor (@dg0yt), @gerar-ryan-immersaview, Nick D'Ademo (@nickdademo), Jim Wang (@jimwang118), Tom Conder (@tomconder),
@toge, and @xiaozhuai.


[vcpkg port]: https://github.com/microsoft/vcpkg/tree/master/ports/mimalloc
