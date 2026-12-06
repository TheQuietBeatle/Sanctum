# Portal pictures

Photos shown in the Relic Room's four picture frames, like windows of the Sanctum looking out
to other cities. This folder is the only place they come from.

Every image here (`.jpg`, `.jpeg` or `.png`, any case) is used, sorted alphabetically by file
name (ignoring case):

| Order | Frame |
| --- | --- |
| 1st | west wall, north (the downloaded pillar gateway) |
| 2nd | east wall, north (stone arch) |
| 3rd | west wall, south (stone arch) |
| 4th | east wall, south (stone arch) |

Dropping, removing or renaming images here is all it takes: the demo reads this folder on the
next run (no rebuild, no code change), and its startup log lists the images in order. With
more than 4, only the first 4 are used; a frame left without an image shows a dark grey
"location N" placeholder. Any size or aspect ratio: the photo is fitted inside the opening
without stretching, with black bars where it does not fill it. Images over 2048 px are halved
at load time. Other files (like this one) are ignored.
