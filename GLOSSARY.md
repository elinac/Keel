# Keel

Windows file manager domain language for Keel. Implementation details live in design docs and code, not here.

## 布局

**窗格**:
当前布局里的一块浏览区域，有自己的路径、历史、选中和视图。
_Avoid_: 标签页, 窗口, 目标栏

**活动窗格**:
接收键盘和命令的那个窗格。同一布局里同时只有一个；每个窗格仍有自己的选中。
_Avoid_: 焦点, 对侧, 选中

**悬停激活**:
由指针在非活动窗格列表上的停留引起的活动窗格变更。
_Avoid_: 悬停选中, 悬停预览, 对侧

**激活停留**:
悬停激活发生前，指针在非活动窗格列表上须停留的时长。
_Avoid_: 悬停延迟, 悬停选中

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

**路径折叠**:
地址栏空间不足时，用一个省略号代表路径中间连续的若干级目录。折叠的只是显示内容，当前路径不变。
_Avoid_: 路径截断, 隐藏目录

**快速定位**:
在活动窗格的当前列表中，按键入的条件选中匹配的文件或目录，不隐藏其他条目。
_Avoid_: 首字母跳转, 快速过滤

**快速过滤**:
在活动窗格的当前列表中，仅显示符合键入条件的文件和目录，不递归查找子目录中的内容。
_Avoid_: 快速定位, 全局搜索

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

## 右键菜单

**右键固定区**:
选中项右键菜单里默认始终留在一级的 Keel 动作，不含第三方扩展。
_Avoid_: 常用菜单, 精简菜单, 置顶区

**右键扩展区**:
第三方与低频 Shell 动词默认进入的二级入口；打开方式、发送到等系统级动词可不在此列。
_Avoid_: 更多, 完整菜单, 系统菜单

**钉选扩展**:
按文件类型记住、最多三条、允许重新出现在一级的扩展项。
_Avoid_: 收藏菜单项, 置顶扩展, 最近使用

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

## 压缩

**压缩包**:
以 zip、7z、tar、gz、tgz 或 tar.gz 存放的一组文件或单个文件，本身仍是一个文件。
_Avoid_: 压缩文件, 归档

**套层压缩包**:
外层是压缩流、里面仍是压缩包的压缩包。tar.gz 和 tgz 是套层压缩包。
_Avoid_: 双层压缩, 二次压缩

**压缩流**:
只含一个文件的压缩结果。后缀是 gz 的就是压缩流，不论里面的字节像不像另一份压缩包。
_Avoid_: 单文件压缩包

**压缩包主名**:
压缩包去掉类型后缀后的名称。套层压缩包去掉整段类型后缀。
_Avoid_: 同名, 完整文件名

**解压落点**:
双击发生时，那个窗格正在列出的可写本地或 UNC 文件夹里，为一次解压新建的文件夹，名称是压缩包主名。
_Avoid_: 目标文件夹, 当前目录, 解压到当前文件夹

**解压**:
把压缩包的内容写进一个新的解压落点。
_Avoid_: 打开

**解压队列**:
一个窗口里依次进行的各次解压。每个窗口各有一条。
_Avoid_: 并行解压
