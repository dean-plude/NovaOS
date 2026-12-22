## qBittorrent downloads a torrent

qBittorrent was Bronze. The app corpus had only opened a `.torrent` and
reached the Add torrent dialog, because the test had no tracker or peer
to download from.

The corpus now runs a small BitTorrent tracker and seeder on the host,
at 10.0.2.2 on QEMU's user network. The corpus's torrent is announced to
that tracker, which answers with the seeder as the one peer. The seeder
speaks BitTorrent's plain TCP protocol and sends each piece asked for.
qBittorrent adds the torrent, gets the peer from the tracker, downloads
the file and lists it as Seeding, and the file on drive C: holds the
torrent's text. It is Silver now.

The test keeps qBittorrent's profile in `C:\Downloads\qbt` with
`--profile`, since `C:\Programs` isn't writable by a user. Its settings
turn off uTP, encryption, DHT, local peer discovery, peer exchange and
the check for a newer version.
