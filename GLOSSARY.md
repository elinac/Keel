# Keel

Windows file manager domain language for Keel. Implementation details live in design docs and code, not here.

## 布局

**窗格**:
当前布局里的一块浏览区域，有自己的路径、历史、选中和视图。
_Avoid_: 标签页, 窗口, 目标栏

**标签页**:
窗口一次切换的整套布局，里面有一个或多个窗格。
_Avoid_: 窗格

**对侧**:
正好两个可见窗格时的另一个窗格。复制和移动不必先标记就落到这里。
_Avoid_: 目标栏, 另一窗口

**目标栏**:
用标记指定的传输目的地。三个及以上可见窗格时，复制和移动只认它。
_Avoid_: 对侧, 另一侧

**地址栏**:
一个窗格的路径。每个可见窗格各有一条；只有一个窗格时也只有一条。
_Avoid_: 窗格标题, 搜索框

**同步浏览**:
正好两个可见窗格时的一种模式。活动窗格沿当前路径进入子文件夹或向上离开时，对侧从自己的文件夹重复同一步。
_Avoid_: 文件夹比较, 目标栏

**文件夹比较**:
正好两个可见窗格时，按名称标出两边顶层条目差异的模式。
_Avoid_: 同步浏览

**空间占比**:
一个文件夹的大小在其直接子项之间的分布。
_Avoid_: 属性

**普通打开**:
在活动窗格打开一个文件夹。本窗口已经有窗格显示该文件夹时，改为激活那一处。
_Avoid_: 在新标签页中打开

## 收藏

**收藏项**:
侧栏「收藏夹」和收藏栏里的同一条，指向一个文件或文件夹。
_Avoid_: 快速访问, 收藏分组

**收藏分组**:
若干收藏夹文件夹共用的一个名称和折叠。
_Avoid_: 收藏名称, 收藏项

**收藏名称**:
一条收藏项在收藏里显示的名称。没有它时，收藏里仍显示这条原本的名称：有别名就用别名，否则用路径末段。
_Avoid_: 重命名, 别名, 收藏分组

**别名**:
一个文件或文件夹在浏览时显示的名称，真实名称不变。
_Avoid_: 收藏名称, 重命名

## FTP places

**FTP connection**:
A saved login target (host, port, security, user) with a stable internal id. It may be shown on the network page when pinned.
_Avoid_: Site, FTP site, server bookmark (when you mean the connection record)

**FTP location**:
A folder or file on an FTP connection, addressed as an internal `keel:ftp:` path under that connection's id.
_Avoid_: UNC, network share, mapped drive

**Network-page pin**:
Marking an FTP connection so it appears in the network page connection list. It is not a favorite of a remote folder.
_Avoid_: Favorite, workspace pin, quick access

**FTP folder favorite** *(phase 2)*:
A starred or quick-access entry whose path is an FTP location. Starred and quick access use the same allow rules.
_Avoid_: Network-page pin, workspace

**FTP workspace** *(phase 2, after favorites)*:
A workspace whose root or panes may mix local/UNC paths with FTP locations.
_Avoid_: Network-page pin, FTP folder favorite
