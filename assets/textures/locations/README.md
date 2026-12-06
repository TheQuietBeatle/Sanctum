# Location pictures

Photos shown in the Relic Room's four picture frames, like windows of the Sanctum looking out
to other cities. Name them:

| File | Frame |
| --- | --- |
| `location1.jpg` | west wall, north (the downloaded pillar gateway) |
| `location2.jpg` | east wall, north (stone arch) |
| `location3.jpg` | west wall, south (stone arch) |
| `location4.jpg` | east wall, south (stone arch) |

Dropping a file here is all it takes: the demo reads this folder on the next run (no rebuild,
no code change). `.jpeg` and `.png` with the same name also work. Any size or aspect ratio:
the photo is fitted inside the opening without stretching, with black bars where it does not
fill it. Images over 2048 px are halved at load time. A missing file shows a dark grey
"location N" placeholder.
