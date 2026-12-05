class Yoink < Formula
  desc "Fast system info fetcher with a spinning 3D logo"
  homepage "https://github.com/vqol/yoink"
  url "https://github.com/vqol/yoink/archive/refs/tags/v0.1.0.tar.gz"
  sha256 "80fde55a2ff78afb4161fe2cfaeb8bd83a21c6f2735a42f3d0216b38b39570af"
  license "MIT"
  head "https://github.com/vqol/yoink.git", branch: "main"

  def install
    system "make", "release"
    bin.install "yoink"
  end

  test do
    assert_match "yoink", shell_output("#{bin}/yoink --version")
    assert_match "\"os\"", shell_output("#{bin}/yoink --json")
  end
end
