# Third-party dashboard files

The dashboard is built with the styles and components of the PocketBase
superuser UI, along with the fonts, icons, and chart library that it uses.
They are copied here unmodified (except as noted) from the versions below and
remain available under their own licenses, which accompany them (see also the
LEGAL file).

| Directory     | Project      | Version            | License    |
|---------------|--------------|--------------------|------------|
| `pocketbase/` | [PocketBase] | v0.40.4 (5cec579)  | MIT        |
| `remixicon/`  | [Remix Icon] | v4.6.0             | Apache-2.0 |
| `ibm-plex/`   | [IBM Plex]   | Sans v23, Mono v20 | OFL-1.1    |
| `uplot/`      | [uPlot]      | v1.6.32            | MIT        |

The PocketBase styles are from `ui/src/css/`, except for `remixicon.css`,
which is Remix Icon's and so is in `remixicon/`. The fonts and uPlot are
the builds that PocketBase distributes (`ui/public/fonts/` and
`ui/public/libs/uplot/`).

Modifications:

- `pocketbase/fonts.css`: the font URLs are made relative to this layout
  (and the Remix Icon cache-busting query is dropped).

To update, copy the same files from the new versions and reapply the above.

[PocketBase]: https://github.com/pocketbase/pocketbase
[Remix Icon]: https://github.com/Remix-Design/RemixIcon
[IBM Plex]:   https://github.com/IBM/plex
[uPlot]:      https://github.com/leeoniya/uPlot
