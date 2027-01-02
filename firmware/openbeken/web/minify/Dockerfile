# Makes the web page smaller for the firmware. The versions of all packages are in package-lock.json.
FROM node:22-bookworm-slim@sha256:c88745c2d38bc82ba20d2bdfdb18423b1d2b8968dbcfc6dbae140044ed14b31e
RUN apt-get update && apt-get install -y --no-install-recommends zopfli && rm -rf /var/lib/apt/lists/*
WORKDIR /minify
COPY package.json package-lock.json ./
RUN npm ci --ignore-scripts
ENV PATH=/minify/node_modules/.bin:$PATH
