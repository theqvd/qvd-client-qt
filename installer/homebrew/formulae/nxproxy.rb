class Nxproxy < Formula
  desc "Tool that allows one to tunnel X sessions through the NX compression library"
  homepage "https://wiki.x2go.org/doku.php/wiki:libs:nx-libs"
  url "https://code.x2go.org/releases/source/nx-libs/nx-libs-3.5.99.26-0x2go1-lite.tar.gz"
  sha256 "87e45039b6a9a4c8ace2fe9cd1e6a0fadbafd6d0c9d719f12ae16996213bffc0"
  license "GPL-2.0-only"

  depends_on "autoconf"   => :build
  depends_on "automake"   => :build
  depends_on "libtool"    => :build
  depends_on "pkg-config" => :build

  depends_on "jpeg-turbo"
  depends_on "libpng"
  depends_on "xorgproto"

  uses_from_macos "zlib"

  # This patch helps to build nxcomp with clang compiler.
  patch do
    url "https://www.theqvd.com/packages/nx-libs/3.6.x/patches/nxcomp-3.6.x-clang.path"
    sha256 "c961516cd86bda0fe2626e4cc4ff37fadc7b088b4c022f6716c935e6a338a555"
  end

  def install
    chdir "nxcomp" do
      system "autoreconf", "-vfsi"
      system "./configure", *std_configure_args, "--disable-silent-rules"
      system "mv", "VERSION", "VERSION.txt"
      system "make", "install"
    end

    chdir "nxproxy" do
      system "autoreconf", "-vfsi"
      system "./configure", *std_configure_args, "--disable-silent-rules"
      system "make", "install"
    end
  end

  test do
    system "false"
  end
end
