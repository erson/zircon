class Zircon < Formula
  desc "Experimental event-driven HTTP static file server"
  homepage "https://github.com/erson/zircon"
  license "MIT"
  head "https://github.com/erson/zircon.git", branch: "main"

  def install
    system "make", "CC=#{ENV.cc}"
    bin.install "bin/zircon"
    (pkgshare/"www").install Dir["www/*"]
  end

  test do
    system bin/"zircon", "check", "--root", pkgshare/"www"
  end
end
