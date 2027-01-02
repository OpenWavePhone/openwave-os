# OpenWave QtPIM patch

`openwave-qtpim.patch` is against Qt's `qtpim` repository at the commit in `scripts/sources.json`. Qt has no released version of it
for Qt 6. `//build/third_party/qtpim` applies the patch to a copy.

- It builds with Qt 6.10.3, and only the libraries for contacts and vCards.
- `QContact::saveDetail` and `removeDetail` can ignore what a detail allows, and `QContactCollection::extendedMetaData` returns all
  entries. Sailfish OS has the same functions in its QtPIM, and `qtcontacts-sqlite-ow` uses them.
